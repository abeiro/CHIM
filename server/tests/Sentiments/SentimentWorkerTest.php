<?php

/**
 * Tests the sentiments worker on PostgreSQL: snapshots, the per-NPC switch, the request log and its cost, the
 * temporary reply cache, the prompt block, the editor route and what a load does to the snapshots.
 */
declare(strict_types=1);

namespace Chim\Tests\Sentiments;

use Chim\Core\DbManager\Editor\EntityEditor;
use Chim\Core\Entities\System\ContextEvent;
use Chim\Core\Entities\System\NpcSentiment;
use Chim\Drivers\Llm\DriverSettings;
use Chim\Drivers\Llm\Drivers\DecisionModelDriver;
use Chim\Lib\PlayerName;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\SentimentManager\SentimentEvaluator;
use Chim\Managers\SentimentManager\SentimentManager;
use Chim\Tests\Sentiments\Support\SentimentTransport;
use Chim\Tests\Workers\Support\WorkerDatabase;
use Chim\Workers\Sentiments\SentimentWorker;
use Chim\Workers\WorkerLimits;
use DateTimeImmutable;
use PHPUnit\Framework\TestCase;

final class SentimentWorkerTest extends TestCase
{
    private ?WorkerDatabase $database = null;
    private SentimentTransport $transport;
    private int $lydia;
    private int $faendal;

    protected function setUp(): void
    {
        $this->database = WorkerDatabase::create();
        PlayerName::set('Varek');
        $this->lydia = $this->database->addNpc('Lydia');
        $this->faendal = $this->database->addNpc('Faendal');
        $this->database->connection->insert('core_llm_connector', ['label' => 'Decisions', 'driver' => 'openrouterjson',
            'url' => DecisionModelDriver::DEFAULT_ENDPOINT, 'model' => DecisionModelDriver::MODEL, 'turbo' => 0, 'enforce_json' => 0]);
        (new ConfigManager())->set(ConfigManager::LLM_DECISIONS, (int) $this->database->connection->lastInsertId());
        $this->transport = new SentimentTransport(['trust' => 4.0, 'loyalty' => 4.0, 'affection' => 3.0]);
    }

    protected function tearDown(): void
    {
        $this->database?->drop();
        PlayerName::set('');
    }

    /** Only an enabled NPC is evaluated; each chain is one logged request with its cost, and a replay is free. */
    public function testEnabledNpcLearnsAndRepliesAreCached(): void
    {
        $this->chain('c1', 1000, [[null, $this->lydia, 'Lydia, follow me.'], [$this->lydia, null, 'I am sworn to carry your burdens.']]);
        $this->chain('c2', 2000, [[$this->faendal, null, 'Hello there.']]);
        ContextEvent::record(WorkerDatabase::PLAYTHROUGH, 'npc.action', 2500, 0, null,
            [['player' => true, 'role' => 'actor'], ['character_id' => $this->lydia, 'role' => 'target']], null, [],
            ['action' => 'items_transferred', 'direction' => 'give', 'items' => [['name' => 'Gold', 'form_id' => '0000000F', 'count' => 100]]], [],
            null, null, new DateTimeImmutable('-1 hour'));
        $this->chain('c3', 3000, [[null, $this->lydia, 'Thank you.'], [$this->lydia, null, 'Always, my Thane.']]);
        self::assertSame(0, $this->worker()->pendingUnits(), 'off by default');

        $this->database->setNpcSetting($this->lydia, ConfigManager::RELATIONSHIP_SENTIMENTS_ENABLED, true);
        self::assertSame(1, $this->worker()->pendingUnits());
        $report = $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(1, $report->unitsDone, implode('; ', $report->toArray(0)['errors'] ?? []));
        self::assertSame(0, $this->worker()->pendingUnits());

        $snapshot = NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia);
        self::assertSame(2, $snapshot['evaluations']);
        self::assertSame(8 + 6, $snapshot['vector']['Trust'], 'round(2 * 4) then round(2 * 4 / sqrt 2)');
        self::assertSame(4 + 3, $snapshot['vector']['Affection']);
        self::assertSame(['Transactional'], array_column($snapshot['labels'], 'type'), 'two warm lines are not yet a friendship; the gold is a trade');
        self::assertCount(2, $this->transport->bodies);
        self::assertSame('Lydia', $this->transport->bodies[0]['state']['speaker']);
        self::assertSame('Varek', $this->transport->bodies[0]['state']['listener']);
        self::assertSame('I am sworn to carry your burdens.', $this->transport->bodies[0]['state']['dialogue']);
        self::assertSame('context_only', $this->transport->bodies[0]['state']['conversation_so_far'][0]['role']);

        $logged = $this->database->connection->fetchAllAssociative('SELECT purpose, status, cost, prompt_tokens, completion_tokens, total_tokens FROM core_llm_request_log ORDER BY id');
        self::assertCount(2, $logged);
        self::assertSame([SentimentEvaluator::LOG_PURPOSE, 'completed', 2419, 278, 2697], [$logged[0]['purpose'], $logged[0]['status'],
            (int) $logged[0]['prompt_tokens'], (int) $logged[0]['completion_tokens'], (int) $logged[0]['total_tokens']]);
        self::assertEqualsWithDelta(0.0000508, (float) $logged[0]['cost'], 1e-9);
        self::assertSame(2, $this->database->count('tmp_sentiment_decision_cache'));

        // A replay from scratch asks nothing: every question is answered from the cache, and nothing is logged.
        $this->database->connection->executeStatement('DELETE FROM core_npc_sentiment_snapshot');
        $this->worker()->run(new WorkerLimits(5, 60));
        self::assertCount(2, $this->transport->bodies);
        self::assertSame(2, $this->database->count('core_llm_request_log'));
        self::assertSame(2, (int) $this->database->connection->fetchOne('SELECT SUM(hits) FROM tmp_sentiment_decision_cache'));
        self::assertSame(14, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['vector']['Trust']);

        // The prompt block of an enabled NPC names the labels; a disabled NPC gets none.
        $block = SentimentManager::promptBlock(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, 3000, 'Lydia', 'Varek');
        self::assertStringContainsString('Transactional', (string) $block);
        self::assertStringNotContainsString('trust', (string) $block, 'feelings under 15 are left out');
        $this->database->setNpcSetting($this->lydia, ConfigManager::RELATIONSHIP_SENTIMENTS_ENABLED, false);
        self::assertNull(SentimentManager::promptBlock(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, 3000, 'Lydia', 'Varek'));

        // The editor shows the same state, without evidence text.
        $answer = (new EntityEditor(\Chim\Core\DbManager\Database::getEntityManager()))->readRelationshipPlayerSentiments('playthrough',
            [WorkerDatabase::PLAYTHROUGH, EntityEditor::RELATIONSHIPS_PATH, (string) $this->lydia, EntityEditor::RELATIONSHIP_PLAYER_SENTIMENTS_PATH], []);
        self::assertSame(['learned', false, 14], [$answer['status'], $answer['enabled'], $answer['vector']['Trust']]);
        self::assertArrayNotHasKey('evidence', $answer['labels'][0] ?? []);
    }

    /** A chain still being spoken waits; a load that removes the events also removes the snapshots built on them. */
    public function testUnsettledChainWaitsAndLoadRewinds(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::RELATIONSHIP_SENTIMENTS_ENABLED, true);
        $this->chain('c1', 1000, [[$this->lydia, null, 'Well met.']]);
        $this->chain('c2', 5000, [[$this->lydia, null, 'Still talking.']], 10);
        $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(1, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['evaluations']);

        $this->worker(time() + 600)->run(new WorkerLimits(5, 60));
        self::assertSame(2, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['evaluations']);
        self::assertSame(2, $this->database->count('core_npc_sentiment_snapshot'));

        $this->database->save(2000);
        $this->database->load(2000);
        $kept = NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia);
        self::assertSame(1, $kept['evaluations'], 'the snapshot that read the later line went with it');
        self::assertSame(1, $this->database->count('core_npc_sentiment_snapshot'));
    }

    /** One unit per run takes turns: an NPC without a snapshot goes before one that already advanced. */
    public function testUnitsTakeTurns(): void
    {
        foreach ([$this->lydia, $this->faendal] as $npc) {
            $this->database->setNpcSetting($npc, ConfigManager::RELATIONSHIP_SENTIMENTS_ENABLED, true);
        }
        $this->chain('c1', 1000, [[$this->lydia, null, 'Well met.']]);
        $this->chain('c2', 1100, [[$this->faendal, null, 'Hello there.']]);
        $this->worker()->run(new WorkerLimits(1, 60));
        self::assertNotNull(NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia), 'the lower ID goes first while both are new');
        $this->chain('c3', 2000, [[$this->lydia, null, 'More to say.']]);
        $this->worker()->run(new WorkerLimits(1, 60));
        self::assertNotNull(NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->faendal), 'Faendal is not kept waiting behind Lydia');
        self::assertSame(1, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['evaluations']);
    }

    /** Without a configured name the player is the character name the game reported for this save. */
    public function testPlayerNameOfTheSave(): void
    {
        PlayerName::set('');
        self::assertSame(['match' => '', 'display' => 'Player'], SentimentManager::playerNamesFor(WorkerDatabase::PLAYTHROUGH));
        $this->database->connection->executeStatement("UPDATE core_playthrough SET character_name = 'Aela Stone' WHERE playthrough_id = ?", [WorkerDatabase::PLAYTHROUGH]);
        self::assertSame(['match' => 'Aela Stone', 'display' => 'Aela Stone'], SentimentManager::playerNamesFor(WorkerDatabase::PLAYTHROUGH));
        PlayerName::set('Varek');
        self::assertSame('Varek', SentimentManager::playerNamesFor(WorkerDatabase::PLAYTHROUGH)['display']);
    }

    /** A hostile attack on the player is one combat decision: Foe evidence and the hostile feelings. */
    public function testHostileCombat(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::RELATIONSHIP_SENTIMENTS_ENABLED, true);
        $this->chain('c1', 1000, [[$this->lydia, null, 'You will pay for that!']]);
        ContextEvent::record(WorkerDatabase::PLAYTHROUGH, 'npc.action', 1100, 0, null,
            [['character_id' => $this->lydia, 'role' => 'actor'], ['player' => true, 'role' => 'target']], null, [], ['action' => 'combat_start'], [],
            null, null, new DateTimeImmutable('-1 hour'));
        $this->transport = new SentimentTransport(['hate' => 4.0], ['combat_intent' => 'hostile']);
        $this->worker()->run(new WorkerLimits(5, 60));
        $snapshot = NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia);
        self::assertSame('npc.action combat_start', $this->transport->bodies[1]['state']['event']);
        self::assertStringContainsString('You will pay for that!', $this->transport->bodies[1]['state']['surrounding_dialogue'][0]);
        self::assertSame(8 + 23, $snapshot['vector']['Hate'], 'round(2 * 4 / sqrt 2 * 4) after one line');
        self::assertContains('Foe', array_column($snapshot['labels'], 'type'));
    }

    /**
     * Records the lines of one chain an hour (or $ageSeconds) ago; null on a side is the player.
     *
     * @param list<array{0: ?int, 1: ?int, 2: string}> $lines Speaker, listener, text.
     */
    private function chain(string $chain, int $gamets, array $lines, int $ageSeconds = 3600): void
    {
        foreach ($lines as $index => [$speaker, $listener, $text]) {
            $side = static fn (?int $id, string $role): array => $id === null ? ['player' => true, 'role' => $role] : ['character_id' => $id, 'role' => $role];
            ContextEvent::record(WorkerDatabase::PLAYTHROUGH, 'dialogue', $gamets + $index, 0, 'spoken',
                [$side($speaker, 'speaker'), $side($listener ?? ($speaker === null ? $this->lydia : null), 'listener')], null, [], ['text' => $text], [],
                null, $chain, new DateTimeImmutable("-{$ageSeconds} seconds"));
        }
    }

    /** A worker that sends to the test transport, at the given time. */
    private function worker(?int $now = null): SentimentWorker
    {
        $transport = $this->transport;

        return new SentimentWorker(
            static fn (int $id): DecisionModelDriver => new DecisionModelDriver(new DriverSettings(
                driver: 'openrouterjson', url: DecisionModelDriver::DEFAULT_ENDPOINT, model: DecisionModelDriver::MODEL, apiKey: 'sk-or-v1-test'
            ), $transport),
            null,
            $now === null ? null : static fn (): int => $now,
        );
    }
}
