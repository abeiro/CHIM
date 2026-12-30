<?php

/**
 * Tests the Background Life action hooks without a database: the payloads, the host's offers and choices.
 */
declare(strict_types=1);

namespace Chim\Tests\Plugins;

use Chim\Managers\BglManager\BglPluginActions;
use Chim\Managers\PluginManager\Api\Hooks;
use Chim\Managers\PluginManager\Api\Payload\BglActionChosenPayload;
use Chim\Managers\PluginManager\Api\Payload\BglActionContext;
use Chim\Managers\PluginManager\Api\Payload\BglActionsPayload;
use Chim\Managers\PluginManager\ManifestReader;
use Chim\Managers\PluginManager\PluginFailures;
use Chim\Managers\PluginManager\PluginHost;
use Chim\Managers\PluginManager\PluginRegistry;
use Chim\Tests\Plugins\Support\FixtureLog;
use InvalidArgumentException;
use PHPUnit\Framework\TestCase;

final class BglActionsTest extends TestCase
{
    private const FIXTURES = __DIR__ . '/Fixtures/plugins';

    private string $registryFile;

    /** @var list<array{string, string}> */
    private array $failures = [];

    protected function setUp(): void
    {
        FixtureLog::reset();
        $this->failures = [];
        $this->registryFile = sys_get_temp_dir() . '/chim-registry-' . bin2hex(random_bytes(4)) . '.php';
    }

    protected function tearDown(): void
    {
        @unlink($this->registryFile);
    }

    public function testBothHooksAreFilters(): void
    {
        self::assertSame(Hooks::FILTER, Hooks::kindOf(Hooks::BGL_ACTIONS_OFFER));
        self::assertSame(Hooks::FILTER, Hooks::kindOf(Hooks::BGL_ACTION_CHOSEN));
    }

    public function testTheContextReadsTheRelationshipEitherWay(): void
    {
        $lovers = self::context(null, ['kinship' => null, 'labels' => ['Lover'], 'feelings' => [], 'learned' => true]);
        self::assertTrue($lovers->hasLabel(['lover']));
        self::assertFalse($lovers->hasLabel(['Bedmate']));
        self::assertNull($lovers->kinship());
        self::assertSame('spouse', self::context(['kinship' => 'spouse', 'labels' => [], 'feelings' => [], 'learned' => false])->kinship());
        self::assertFalse(self::context()->hasLabel(['Lover']));
    }

    public function testAnOfferIsChecked(): void
    {
        $payload = (new BglActionsPayload(self::context()))->offer('make_love', ' They make love. ', ['mood' => 'How it felt.']);
        self::assertSame([['name' => 'make_love', 'description' => 'They make love.', 'arguments' => ['mood' => 'How it felt.']]], $payload->offers);
        foreach ([['Make-Love', 'x', []], ['make_love', '', []], ['make_love', 'x', ['name' => 'y']], ['make_love', 'x', ['Mood' => 'y']]] as [$name, $text, $arguments]) {
            try {
                $payload->offer($name, $text, $arguments);
                self::fail("{$name} should be refused");
            } catch (InvalidArgumentException) {
                self::addToAssertionCount(1);
            }
        }
        $full = $payload->offer('a_b', 'x')->offer('c_d', 'x')->offer('e_f', 'x');
        self::assertCount(BglActionsPayload::MAX_OFFERS, $full->offers, 'more than three are ignored');
    }

    public function testAChoiceRecordsOrRefuses(): void
    {
        $chosen = new BglActionChosenPayload(self::context(), 'make_love');
        self::assertSame('They did.', $chosen->record(' They did. ')->text);
        self::assertSame('not_lovers', $chosen->refuse('not_lovers')->refusal);
        $this->expectException(InvalidArgumentException::class);
        $chosen->record('');
    }

    public function testOffersKeepTheirOwnerAndCoreNamesAreDropped(): void
    {
        $actions = new BglPluginActions($this->host(['lovers', 'alpha']));
        $offers = $actions->offers(self::context(null, ['kinship' => null, 'labels' => ['Lover'], 'feelings' => [], 'learned' => true]));

        self::assertSame([['plugin' => 'lovers', 'name' => 'make_love', 'description' => 'Lydia and Farengar make love.',
            'arguments' => ['mood' => 'How it felt, in two words.']]], $offers);
        self::assertSame(['lovers'], FixtureLog::$registered, 'a plugin without the hook is not loaded');
        self::assertSame([], $actions->offers(self::context()), 'no relationship, no offer');
        self::assertSame([], $this->failures);
    }

    public function testTheChoiceIsReadAndOnlyTheOwnerRunsIt(): void
    {
        $actions = new BglPluginActions($this->host(['lovers']));
        $context = self::context(['kinship' => 'spouse', 'labels' => [], 'feelings' => [], 'learned' => false]);
        $offers = $actions->offers($context);

        self::assertNull(BglPluginActions::chosen('{"action": {"name": "travel", "place": "Riverwood"}}', $offers));
        self::assertNull(BglPluginActions::chosen('not json', $offers));
        $chosen = BglPluginActions::chosen("```json\n{\"action\": {\"name\": \"Make_Love\", \"mood\": \" shy \", \"other\": \"x\"}}\n```", $offers);
        self::assertSame(['make_love', ['mood' => 'shy']], [$chosen['offer']['name'], $chosen['arguments']]);
        self::assertSame(['text' => 'Lydia and Farengar spent a shy hour together.', 'reason' => null],
            $actions->run($context, $chosen['offer'], $chosen['arguments']));
        self::assertSame(['text' => null, 'reason' => 'unknown_action'], $actions->run($context, ['plugin' => 'lovers', 'name' => 'other'], []));
        self::assertSame(['text' => null, 'reason' => 'not_declared'], $actions->run($context, ['plugin' => 'alpha', 'name' => 'make_love'], []));
    }

    public function testThePromptListsTheOffers(): void
    {
        self::assertSame('', BglPluginActions::promptText([]));
        self::assertSame("More actions fit here:\n- {\"name\": \"make_love\", \"mood\": \"...\" (How it felt.)}: They make love.",
            BglPluginActions::promptText([['plugin' => 'lovers', 'name' => 'make_love', 'description' => 'They make love.', 'arguments' => ['mood' => 'How it felt.']]]));
    }

    /**
     * @param array{kinship: ?string, labels: list<string>, feelings: array<string, int>, learned: bool}|null $toward
     * @param array{kinship: ?string, labels: list<string>, feelings: array<string, int>, learned: bool}|null $from
     */
    private static function context(?array $toward = null, ?array $from = null): BglActionContext
    {
        return new BglActionContext(BglActionContext::AFTER_TALK, 'p', 100, 1, 1, 'Lydia', 2, 'Farengar', 11, 'Dragonsreach', true,
            [['speaker' => 'Lydia', 'text' => 'Hello.']], 'They talked.', $toward, $from);
    }

    /**
     * @param list<string> $ids
     */
    private function host(array $ids): PluginHost
    {
        $reader = new ManifestReader();
        PluginRegistry::build(array_map(static fn (string $id) => $reader->read(self::FIXTURES . '/' . $id), $ids), [], self::FIXTURES)
            ->writeTo($this->registryFile);
        $test = $this;

        return new PluginHost(PluginRegistry::load($this->registryFile), self::FIXTURES, new class ($test) implements PluginFailures {
            public function __construct(private readonly BglActionsTest $test)
            {
            }

            public function record(string $id, string $error): bool
            {
                return $this->test->countFailure($id, $error);
            }
        });
    }

    /**
     * Records a failure of the fake counter; never switches a plugin off.
     */
    public function countFailure(string $id, string $error): bool
    {
        $this->failures[] = [$id, $error];

        return false;
    }
}
