<?php

/**
 * Tests driver selection, API key lookup, and the processing loop of LLMWrapper.
 */
declare(strict_types=1);

namespace Chim\Tests\Llm;

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\ApiBadge;
use Chim\Core\Entities\System\ApiKeyPolicy;
use Chim\Core\Entities\Base\AbstractApiBadge;
use Chim\Drivers\Llm\Drivers\DecisionModelDriver;
use Chim\Drivers\Llm\DriverSettings;
use Chim\Drivers\Llm\Exception\DriverConfigurationException;
use Chim\Drivers\Llm\Exception\FirstTextTimeoutException;
use Chim\Drivers\Llm\Exception\ResponseParseException;
use Chim\Drivers\Llm\LLMFailover;
use Chim\Drivers\Llm\LLMRequest;
use Chim\Drivers\Llm\LLMWrapper;
use Chim\Drivers\Llm\Logging\LlmRequestRecorder;
use Chim\Drivers\Llm\Response\DialogueResponseParser;
use Chim\Drivers\Llm\StreamHandle;
use Chim\Drivers\Llm\StreamResult;
use Chim\Tests\Llm\Support\FakeTransport;
use Chim\Tests\Llm\Support\TestLlmConnector;
use Chim\Tests\Support\AbsentSharedKeyStore;
use Chim\Lib\SharedKeyStore;
use PDO;
use Doctrine\DBAL\DriverManager;
use Doctrine\ORM\EntityManager;
use Doctrine\ORM\ORMSetup;
use Doctrine\ORM\Tools\SchemaTool;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;
use Throwable;

final class LLMWrapperTest extends TestCase
{
    private const MESSAGES = [['role' => 'user', 'content' => 'Hello.']];

    private static int $badgeId;
    private static int $emptyBadgeId;

    /**
     * Stores two API badges in an in-memory SQLite database read through ApiBadge.
     */
    public static function setUpBeforeClass(): void
    {
        $configuration = ORMSetup::createAttributeMetadataConfiguration([__DIR__ . '/../../core/entities/base'], true);
        $configuration->enableNativeLazyObjects(true);
        $connection = DriverManager::getConnection(['driver' => 'pdo_sqlite', 'memory' => true], $configuration);
        $entityManager = new EntityManager($connection, $configuration);
        (new SchemaTool($entityManager))->createSchema([$entityManager->getClassMetadata(AbstractApiBadge::class)]);

        $badge = new AbstractApiBadge('openrouter', 'sk-or-v1-from-badge');
        $emptyBadge = new AbstractApiBadge('empty', '  ');
        $entityManager->persist($badge);
        $entityManager->persist($emptyBadge);
        $entityManager->flush();
        self::$badgeId = (int) $badge->getId();
        self::$emptyBadgeId = (int) $emptyBadge->getId();

        Database::bootWith($entityManager);
    }

    /**
     * The driver column selects the adapter, ignoring case and surrounding spaces.
     */
    public function testDriverIsSelectedFromConnector(): void
    {
        $openRouter = LLMWrapper::fromConnector(
            new TestLlmConnector(['driver' => ' OpenRouterJSON ', 'apiBadgeId' => self::$badgeId]),
            new FakeTransport([])
        );
        $openAi = LLMWrapper::fromConnector(new TestLlmConnector(['driver' => 'openaijson']), new FakeTransport([]));

        $this->assertSame('openrouterjson', $openRouter->getDriverName());
        $this->assertSame('openaijson', $openAi->getDriverName());
    }

    /**
     * The API key is read from the connector's badge and sent as a bearer token.
     */
    public function testApiKeyComesFromBadge(): void
    {
        $transport = new FakeTransport([]);
        $wrapper = LLMWrapper::fromConnector(new TestLlmConnector(['apiBadgeId' => self::$badgeId]), $transport);
        $wrapper->open(new LLMRequest(self::MESSAGES));

        $this->assertSame('Bearer sk-or-v1-from-badge', $transport->requests[0]->getHeaders()['Authorization']);
        $this->assertEquals(1.0, $transport->lastBody()['temperature']);
    }

    /** A comment needs its speech fields before any prefill, without changing a later schema-enabled retry. */
    public function testCommentFormatFollowsTheConnector(): void {
        $parser = new DialogueResponseParser(speechOnly: true);
        $request = LLMRequest::forDialogue(self::MESSAGES, $parser)->withMeta(['purpose' => 'event_comment']);
        $transport = new FakeTransport([]);
        $plain = new TestLlmConnector([
            'apiBadgeId' => self::$badgeId, 'jsonSchema' => 0, 'enforceJson' => 0, 'prefillJson' => 1,
        ]);
        $wrapper = LLMWrapper::fromConnector($plain, $transport);
        $wrapper->open($request);
        $messages = $transport->lastBody()['messages'];
        $this->assertStringContainsString('Use ONLY this JSON object', $messages[1]['content']);
        $example = explode("```json\n", $messages[1]['content'])[1];
        $fields = json_decode(explode("\n```", $example)[0], true, flags: JSON_THROW_ON_ERROR);
        $this->assertSame(array_keys($parser->getFieldDefinitions()), array_keys($fields));
        $this->assertSame(['role' => 'assistant', 'content' => '{'], $messages[2]);

        $wrapper->open($request->withMeta(['purpose' => 'dialogue.director.scene.line']));
        $this->assertSame([...self::MESSAGES, $messages[2]], $transport->lastBody()['messages']);

        $structured = new TestLlmConnector(['apiBadgeId' => self::$badgeId]);
        LLMWrapper::fromConnector($structured, $transport)->open($request);
        $this->assertSame(self::MESSAGES, $transport->lastBody()['messages']);
    }

    /**
     * Lists unusable connector settings and the expected explanation.
     *
     * @return array<string, array{array<string, mixed>, string}>
     */
    public static function invalidConnectors(): array
    {
        return [
            'unknown driver' => [['driver' => 'koboldcpp'], 'unknown driver "koboldcpp"; supported drivers are openaijson, openrouterjson.'],
            'no driver' => [['driver' => null], 'unknown driver'],
            'no URL' => [['url' => ''], 'needs both a URL and a model'],
            'no model' => [['model' => null], 'needs both a URL and a model'],
            'bad URL' => [['url' => 'file:///etc/passwd', 'apiBadgeId' => 0], 'needs an http or https URL'],
            'no badge' => [['apiBadgeId' => null], 'needs an API key; assign an API badge'],
            'missing badge' => [['apiBadgeId' => 999], 'refers to API badge #999, which does not exist'],
        ];
    }

    /**
     * Unusable connectors are rejected with an actionable message and no fallback.
     *
     * @param array<string, mixed> $values
     */
    #[DataProvider('invalidConnectors')]
    public function testInvalidConnectorsAreRejected(array $values, string $expectedMessage): void
    {
        if (($values['apiBadgeId'] ?? null) === 0) {
            $values['apiBadgeId'] = self::$badgeId;
        }

        $this->expectException(DriverConfigurationException::class);
        $this->expectExceptionMessageIsOrContains($expectedMessage);
        LLMWrapper::fromConnector(new TestLlmConnector($values), new FakeTransport([]));
    }

    /**
     * A badge whose key is blank is reported instead of sending an empty bearer token.
     */
    public function testEmptyBadgeKeyIsRejected(): void
    {
        $this->expectException(DriverConfigurationException::class);
        $this->expectExceptionMessageIsOrContains('has an empty API key');
        LLMWrapper::fromConnector(new TestLlmConnector(['apiBadgeId' => self::$emptyBadgeId]), new FakeTransport([]));
    }

    /**
     * A badge left empty, like a new install's OpenRouter badge, uses the only matching DwemerDistro global key.
     */
    public function testEmptyBadgeUsesTheOnlyGlobalKey(): void
    {
        ApiBadge::useSharedKeys(new class implements SharedKeyStore {
            /** Has the global key store. */
            public function state(): string
            {
                return self::AVAILABLE;
            }

            /** Lists one OpenRouter key. */
            public function catalog(): array
            {
                return [['key_id' => 'k1', 'provider' => 'openrouter', 'label' => 'OpenRouter', 'origin' => 'https://openrouter.ai']];
            }

            /** Binds nothing. */
            public function bind(PDO $db, string $keyId, string $provider, string $kind, string $endpoint, callable $write): array
            {
                return ['outcome' => 'not_prepared', 'id' => null];
            }

            /** Gives the listed key's secret. */
            public function resolve(string $keyId, string $provider, string $kind, string $endpoint): string
            {
                return 'sk-or-v1-global';
            }
        });
        try {
            $transport = new FakeTransport([]);
            LLMWrapper::fromConnector(new TestLlmConnector(['apiBadgeId' => self::$emptyBadgeId]), $transport)->open(new LLMRequest(self::MESSAGES));

            $this->assertSame('Bearer sk-or-v1-global', $transport->requests[0]->getHeaders()['Authorization']);
        } finally {
            ApiBadge::useSharedKeys(new AbsentSharedKeyStore());
        }
    }

    /**
     * The decision path takes only decision connectors with a key, and sends the key only to a decisions endpoint.
     */
    public function testDecisionPathTakesOnlyDecisionConnectors(): void
    {
        $seeded = ['model' => DecisionModelDriver::ROUTER_MODEL, 'apiBadgeId' => self::$badgeId];
        $this->assertSame(DecisionModelDriver::DEFAULT_ENDPOINT, LLMWrapper::forDecisionConnector(new TestLlmConnector($seeded))->getEndpoint());
        $local = LLMWrapper::forDecisionConnector(new TestLlmConnector(['url' => 'http://127.0.0.1:8080/api/alpha/decisions'] + $seeded));
        $this->assertSame('http://127.0.0.1:8080/api/alpha/decisions', $local->getEndpoint());

        foreach ([
            'chat model' => [['model' => 'google/gemini-2.5-flash', 'apiBadgeId' => self::$badgeId], 'not a decision connector'],
            'no badge' => [['model' => DecisionModelDriver::MODEL], 'needs an API key'],
            'cleartext remote' => [['url' => 'http://openrouter.ai/api/alpha/decisions'] + $seeded, 'needs an HTTP or HTTPS decisions endpoint'],
            'other host' => [['url' => 'https://example.com/v1/chat/completions'] + $seeded, 'needs an HTTP or HTTPS decisions endpoint'],
            'credentials' => [['url' => 'https://user:pass@openrouter.ai/api/alpha/decisions'] + $seeded, 'needs an HTTP or HTTPS decisions endpoint'],
        ] as $case => [$values, $message]) {
            try {
                LLMWrapper::forDecisionConnector(new TestLlmConnector($values), new FakeTransport([]));
                $this->fail("{$case} should be rejected.");
            } catch (DriverConfigurationException $exception) {
                $this->assertStringContainsString($message, $exception->getMessage(), $case);
            }
        }

        // The dialogue guard is unchanged: a decision connector still cannot generate dialogue.
        $this->assertTrue(LLMWrapper::isDecisionOnly(DecisionModelDriver::MODEL, []));

        $nano = LLMWrapper::forDecisionConnector(new TestLlmConnector(['url' => DecisionModelDriver::NANOGPT_ENDPOINT, 'model' => DecisionModelDriver::MODEL] + $seeded));
        $this->assertSame(DecisionModelDriver::NANOGPT_ENDPOINT, $nano->getEndpoint());
    }

    /**
     * Each decision origin takes only its own provider's global keys; every other host takes none.
     */
    public function testDecisionKeyPolicyKeepsEachKeyOnItsOrigin(): void
    {
        $use = static fn (string $url): array => ApiKeyPolicy::connectorUse('llm', ['driver' => 'openaijson', 'url' => $url, 'model' => DecisionModelDriver::MODEL]);

        $nano = $use(DecisionModelDriver::NANOGPT_ENDPOINT);
        $this->assertSame([ApiKeyPolicy::NANOGPT_DECISION_DRIVER, 'https://api.nano-gpt.com'], [$nano['driver'], $nano['origin']]);
        $this->assertTrue(ApiKeyPolicy::allows('llm', $nano['driver'], 'custom_openai'));
        $this->assertFalse(ApiKeyPolicy::allows('llm', $nano['driver'], 'openrouter'));
        $this->assertFalse(ApiKeyPolicy::allows('llm', $nano['driver'], 'ploofy'));

        $router = $use(DecisionModelDriver::DEFAULT_ENDPOINT);
        $this->assertSame(ApiKeyPolicy::OPENROUTER_DECISION_DRIVER, $router['driver']);
        $this->assertFalse(ApiKeyPolicy::allows('llm', $router['driver'], 'custom_openai'));

        foreach (['http://api.nano-gpt.com/api/v1/decisions', 'https://api.nano-gpt.com:8443/api/v1/decisions',
            'https://nano-gpt.com/api/v1/decisions', 'https://api.nano-gpt.com.example.com/api/v1/decisions',
            'https://example.com/api/v1/decisions'] as $url) {
            $this->assertSame([], $use($url)['providers'], $url);
        }
        $this->assertArrayNotHasKey(ApiKeyPolicy::NANOGPT_DECISION_DRIVER, ApiKeyPolicy::table()['llm']);
    }

    /**
     * The loop helper passes each update to the callback and returns the validated reply.
     */
    public function testRunPassesUpdatesAndReturnsReply(): void
    {
        $transport = FakeTransport::fromFile(__DIR__ . '/fixtures/openrouter-dialogue.sse', 64);
        $wrapper = LLMWrapper::fromConnector(new TestLlmConnector(['apiBadgeId' => self::$badgeId]), $transport);
        $spokenText = '';

        $response = $wrapper->run(
            LLMRequest::forDialogue(self::MESSAGES, new DialogueResponseParser()),
            static function (StreamResult $result) use (&$spokenText): void {
                $spokenText .= $result->getFragment('message');
            }
        );

        $this->assertSame($response->getField('message'), $spokenText);
        $this->assertSame(1, $transport->lastConnection->closeCount);
    }

    /**
     * Returning false from the callback cancels the request and releases the connection.
     */
    public function testRunCanBeCancelledByCallback(): void
    {
        $transport = FakeTransport::fromFile(__DIR__ . '/fixtures/openrouter-dialogue.sse', 64);
        $wrapper = LLMWrapper::fromConnector(new TestLlmConnector(['apiBadgeId' => self::$badgeId]), $transport);

        $response = $wrapper->run(
            LLMRequest::forDialogue(self::MESSAGES, new DialogueResponseParser()),
            static fn (StreamResult $result): bool => !isset($result->fields['character'])
        );

        $this->assertNull($response);
        $this->assertSame(1, $transport->lastConnection->closeCount);
    }

    /**
     * The connection is released when the loop stops because of an invalid reply.
     */
    public function testRunReleasesConnectionOnFailure(): void
    {
        $transport = new FakeTransport([
            "data: {\"choices\":[{\"delta\":{\"content\":\"nope\"},\"finish_reason\":\"stop\"}]}\n\n",
        ]);
        $wrapper = LLMWrapper::fromConnector(new TestLlmConnector(['apiBadgeId' => self::$badgeId]), $transport);

        try {
            $wrapper->run(LLMRequest::forDialogue(self::MESSAGES, new DialogueResponseParser()), static fn (): null => null);
            $this->fail('The invalid reply should have been rejected.');
        } catch (ResponseParseException) {
        }

        $this->assertSame(1, $transport->lastConnection->closeCount);
    }

    /**
     * One request object can be opened twice, because each stream gets its own parser copy.
     */
    public function testRequestCanBeReused(): void
    {
        $transport = FakeTransport::fromFile(__DIR__ . '/fixtures/openrouter-dialogue.sse', 100000);
        $wrapper = LLMWrapper::fromConnector(new TestLlmConnector(['apiBadgeId' => self::$badgeId]), $transport);
        $request = LLMRequest::forDialogue(self::MESSAGES, new DialogueResponseParser());

        $first = $wrapper->run($request, static fn (): null => null);
        $second = $wrapper->run($request, static fn (): null => null);

        $this->assertSame($first->data, $second->data);
    }

    /**
     * A first attempt silent past the first-text deadline is logged as that failure, closed unread, and the backup answers.
     */
    public function testSilentFirstAttemptIsAbandonedForTheBackup(): void
    {
        $recorder = new class () implements LlmRequestRecorder {
            /** @var list<Throwable|null> */
            public array $errors = [];

            // Gives each request its own log ID.
            public function started(LLMRequest $request, DriverSettings $settings, ?array $requestBody): ?int
            {
                return count($this->errors) + 1;
            }

            // Keeps the failure each request ended with, in order.
            public function finished(int $logId, ?StreamHandle $stream, ?Throwable $error, float $seconds): void
            {
                $this->errors[] = $error;
            }
        };
        $silent = new FakeTransport([], stallAtEnd: true);
        $answering = FakeTransport::fromFile(__DIR__ . '/fixtures/openrouter-dialogue.sse', 64);
        $connector = new TestLlmConnector(['apiBadgeId' => self::$badgeId]);
        $failover = new LLMFailover(
            LLMWrapper::fromConnector($connector, $silent, $recorder),
            static fn (): LLMWrapper => LLMWrapper::fromConnector($connector, $answering, $recorder),
            0.05
        );
        $attempts = [];
        $spokenText = '';

        $response = $failover->run(
            LLMRequest::forDialogue(self::MESSAGES, new DialogueResponseParser()),
            static function (int $attempt) use (&$attempts, &$spokenText): callable {
                $attempts[] = $attempt;
                $spokenText = '';

                return static function (StreamResult $result) use (&$spokenText): void {
                    $spokenText .= $result->getFragment('message');
                };
            }
        );

        $this->assertSame([LLMFailover::PRIMARY_ATTEMPT, LLMFailover::BACKUP_ATTEMPT], $attempts);
        $this->assertTrue($failover->usedBackup());
        $this->assertSame($response->getField('message'), $spokenText);
        $this->assertInstanceOf(FirstTextTimeoutException::class, $recorder->errors[0]);
        $this->assertNull($recorder->errors[1]);
        // The abandoned attempt's connection was closed, so nothing it sends later can be read.
        $this->assertGreaterThanOrEqual(1, $silent->lastConnection->closeCount);
    }
}
