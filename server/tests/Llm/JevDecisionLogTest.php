<?php

/**
 * Tests that Jev decision requests, such as the two-step action resolver's, are recorded in the LLM request log on PostgreSQL.
 */
declare(strict_types=1);

namespace Chevo\Tests\Llm;

use Chevo\Drivers\Llm\DriverSettings;
use Chevo\Drivers\Llm\Drivers\JevDecisionsDriver;
use Chevo\Drivers\Llm\Exception\ResponseParseException;
use Chevo\Tests\Llm\Support\FakeTransport;
use Chevo\Tests\Workers\Support\WorkerDatabase;
use PHPUnit\Framework\TestCase;

final class JevDecisionLogTest extends TestCase
{
    private const API_KEY = 'sk-or-v1-jev-test-key';

    private ?WorkerDatabase $database = null;

    /**
     * Creates a temporary schema.
     */
    protected function setUp(): void
    {
        $this->database = WorkerDatabase::create();
        if ($this->database === null) {
            self::markTestSkipped('PostgreSQL is not available.');
        }
    }

    /**
     * Drops the temporary schema.
     */
    protected function tearDown(): void
    {
        $this->database?->drop();
    }

    /**
     * A decision is recorded with the body it sent and the reply it got; the API key, sent in a header, is not stored.
     */
    public function testDecisionIsRecorded(): void
    {
        $reply = '{"answers": {"q1": {"type": "choice", "choice": "take_seat", "probabilities": {"take_seat": 0.75, "none": 0.25}}}}';

        $answer = $this->driver([$reply])->choose('{"line": "take a seat"}', 'Pick the action the reply carries out.',
            ['take_seat' => 'Sit down.', 'none' => 'No action.'], 5.0, 65536);

        self::assertSame(['take_seat' => 0.75, 'none' => 0.25], $answer);
        $row = $this->database->connection->fetchAssociative('SELECT * FROM core_llm_request_log ORDER BY id DESC LIMIT 1');
        self::assertSame([JevDecisionsDriver::LOG_PURPOSE, 'completed', $reply], [$row['purpose'], $row['status'], $row['response_content']]);
        self::assertStringContainsString('take a seat', (string) $row['request_body']);
        self::assertStringNotContainsString(self::API_KEY, json_encode($row), 'the key is never stored');
    }

    /**
     * A reply that is not a usable answer is recorded as failed, with the reply and the error.
     */
    public function testRefusedReplyIsRecordedAsFailed(): void
    {
        try {
            $this->driver(['{"answers": {}}'])->choose('{"line": "hello"}', 'Pick one.', ['a' => 'A.', 'b' => 'B.'], 5.0, 65536);
            self::fail('The reply must be refused.');
        } catch (ResponseParseException) {
        }

        $row = $this->database->connection->fetchAssociative('SELECT * FROM core_llm_request_log ORDER BY id DESC LIMIT 1');
        self::assertSame(['failed', '{"answers": {}}', ResponseParseException::class], [$row['status'], $row['response_content'], $row['error_class']]);
    }

    /**
     * Returns a Jev driver whose transport answers the given chunks.
     *
     * @param list<string> $chunks
     */
    private function driver(array $chunks): JevDecisionsDriver
    {
        return new JevDecisionsDriver(new DriverSettings(
            driver: 'openrouterjson',
            url: 'https://openrouter.ai/api/alpha/decisions',
            model: 'typesafe/jev-1.13',
            apiKey: self::API_KEY,
        ), new FakeTransport($chunks));
    }
}
