<?php

/**
 * Tests the sentiments worker on PostgreSQL: snapshots, the per-NPC switch, the request log and its cost, the
 * temporary reply cache, the prompt block, the editor route and what a load does to the snapshots.
 */
declare(strict_types=1);

namespace Chim\Tests\Sentiments;

use Chim\Core\DbManager\Dao\ContextEventDAO;
use Chim\Core\DbManager\Editor\EntityEditor;
use Chim\Core\Entities\System\ContextEvent;
use Chim\Core\Entities\System\NpcSentiment;
use Chim\Drivers\Llm\DriverSettings;
use Chim\Drivers\Llm\Drivers\DecisionModelDriver;
use Chim\Lib\PlayerName;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\SentimentManager\SentimentClassifier;
use Chim\Managers\SentimentManager\SentimentEvaluator;
use Chim\Managers\SentimentManager\SentimentEngine;
use Chim\Managers\SentimentManager\SentimentManager;
use Chim\Managers\SentimentManager\SentimentParameters;
use Chim\Managers\SentimentManager\SentimentQuestions;
use Chim\Managers\SentimentManager\SentimentReport;
use Chim\Managers\SentimentManager\SentimentSeeds;
use Chim\Managers\WorldManager\WorldManager;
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

    /** An NPC deleted after it spoke is no candidate: its lines keep its id, but no snapshot can be stored for it. */
    public function testDeletedNpcIsNoCandidate(): void
    {
        $gone = $this->database->addNpc('Sven');
        $this->chain('d1', 1000, [[null, $gone, 'Hello, Sven.'], [$gone, null, 'Hello.']]);
        $this->chain('d2', 1100, [[$gone, $this->lydia, 'Lydia, a song?'], [$this->lydia, $gone, 'No.']]);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        $this->database->connection->executeStatement('DELETE FROM core_npc WHERE character_id = ?', [$gone]);
        self::assertNotContains($gone, \Chim\Core\DbManager\Dao\ContextEventDAO::findPlayerConversationPartners(WorkerDatabase::PLAYTHROUGH, 100));
        self::assertSame([], \Chim\Core\DbManager\Dao\ContextEventDAO::findNpcConversationPairs(WorkerDatabase::PLAYTHROUGH, 100));
        $report = $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(0, $report->unitsFailed, implode('; ', $report->toArray(0)['errors'] ?? []));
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
        self::assertSame(2, $this->worker()->pendingUnits(), 'on by default');

        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_ENABLED, false);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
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
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, false);
        self::assertNull(SentimentManager::promptBlock(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, 3000, 'Lydia', 'Varek'));

        // The editor shows the same state, without evidence text.
        $answer = (new EntityEditor(\Chim\Core\DbManager\Database::getEntityManager()))->readPlayerSentiments('playthrough',
            [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia, EntityEditor::PLAYER_SENTIMENTS_PATH], []);
        self::assertSame(['learned', false, 14], [$answer['status'], $answer['enabled'], $answer['vector']['Trust']]);
        self::assertArrayNotHasKey('evidence', $answer['labels'][0] ?? []);
    }

    /** A chain still being spoken waits; a load that removes the events also removes the snapshots built on them. */
    public function testUnsettledChainWaitsAndLoadRewinds(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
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
            $this->database->setNpcSetting($npc, ConfigManager::SENTIMENTS_ENABLED, true);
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

    /** An NPC's own reaction strength and prompt floor change what it learns and says; Global fade 0 keeps feelings. */
    public function testSettingsChangeTheLearning(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_REACTION_STRENGTH, 8.0);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_PROMPT_MIN_FEELING, 0);
        (new ConfigManager())->set(ConfigManager::SENTIMENTS_FADE_DAYS, 0.0);
        $this->chain('c1', 1000, [[$this->lydia, null, 'Well met.']]);
        $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(16, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['vector']['Trust'], 'round(2 * 8)');
        $far = 1000 + 10_000 * WorldManager::GAMETS_PER_DAY;
        $block = (string) SentimentManager::promptBlock(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, $far, 'Lydia', 'Varek');
        self::assertStringContainsString('trust 16/100', $block, 'no fade, and the floor of 0 names it');

        $answer = (new EntityEditor(\Chim\Core\DbManager\Database::getEntityManager()))->readPlayerSentiments('playthrough',
            [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia, EntityEditor::PLAYER_SENTIMENTS_PATH], []);
        self::assertSame(['reaction_strength' => 8.0, 'npc_reaction_strength' => 6.0, 'min_reaction' => 0.9, 'fade_days' => 0.0, 'prompt_min_feeling' => 0, 'prompt_feelings' => 5], $answer['settings']);
        self::assertNull($answer['recalculation']);
    }

    /** The worker stops at the requests of one pass and at the hourly budget; cached answers cost nothing. */
    public function testPassAndHourlyBudget(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
        $this->chain('c1', 1000, [[$this->lydia, null, 'One.']]);
        $this->chain('c2', 2000, [[$this->lydia, null, 'Two.']]);
        $this->chain('c3', 3000, [[$this->lydia, null, 'Three.']]);
        $config = new ConfigManager();
        $config->set(ConfigManager::SENTIMENTS_EVALUATIONS_PER_PASS, 1);
        $config->set(ConfigManager::SENTIMENTS_REQUESTS_PER_HOUR, 2);
        $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(1, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['evaluations']);
        $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(2, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['evaluations']);
        $report = $this->worker()->run(new WorkerLimits(5, 60))->toArray(0);
        self::assertSame('hourly_request_budget_used', $report['reason'] ?? null);
        self::assertCount(2, $this->transport->bodies);
        self::assertSame(0, SentimentWorker::remainingBudget($config));
        $config->set(ConfigManager::SENTIMENTS_REQUESTS_PER_HOUR, 0);
        self::assertNull(SentimentWorker::remainingBudget($config), '0 sets no limit');
    }

    /** Backfill "from now on": the start is stored at once and earlier history is never read. */
    public function testBackfillFromNow(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
        (new ConfigManager())->set(ConfigManager::SENTIMENTS_BACKFILL, 'now');
        $this->chain('c1', 1000, [[$this->lydia, null, 'Before.']]);
        $this->worker()->run(new WorkerLimits(5, 60));
        $start = NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia);
        self::assertSame([0, 1000], [$start['evaluations'], $start['state']['start']['gamets']]);
        self::assertCount(0, $this->transport->bodies);
        $this->chain('c2', 2000, [[$this->lydia, null, 'After.']]);
        $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(1, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['evaluations']);
        self::assertSame('After.', $this->transport->bodies[0]['state']['dialogue']);

        // Last days: an NPC first seen later starts at the newest event at or before the window.
        (new ConfigManager())->set(ConfigManager::SENTIMENTS_BACKFILL, 'days');
        (new ConfigManager())->set(ConfigManager::SENTIMENTS_BACKFILL_DAYS, 1.0);
        $this->chain('c3', 2000 + 3 * WorldManager::GAMETS_PER_DAY, [[$this->faendal, null, 'Much later.']]);
        self::assertSame(2000, SentimentManager::backfillStart(new ConfigManager(), WorkerDatabase::PLAYTHROUGH)['gamets']);
    }

    /** A recalculation replays the history with the current settings from the cache and then replaces the snapshots. */
    public function testRecalculation(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
        $this->chain('c1', 1000, [[$this->lydia, null, 'Well met.']]);
        $this->chain('c2', 2000, [[$this->lydia, null, 'Again.']]);
        $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(14, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['vector']['Trust']);
        self::assertCount(2, $this->transport->bodies);

        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_REACTION_STRENGTH, 8.0);
        $editor = new EntityEditor(\Chim\Core\DbManager\Database::getEntityManager());
        $key = [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia, EntityEditor::SENTIMENTS_RECALCULATION_PATH];
        $estimate = $editor->sentimentsRecalculation('playthrough', $key, 'GET', []);
        self::assertSame([2, true, null], [$estimate['estimated_evaluations'], $estimate['complete'], $estimate['recalculation']]);
        try {
            $editor->sentimentsRecalculation('playthrough', $key, 'POST', []);
            self::fail('POST needs the confirmation');
        } catch (\Chim\Core\DbManager\Editor\EditError) {
        }
        $queued = $editor->sentimentsRecalculation('playthrough', $key, 'POST', ['confirm' => true]);
        self::assertSame([true, 0, 2], [$queued['queued'], $queued['recalculation']['evaluations'], $queued['recalculation']['estimated_evaluations']]);
        self::assertSame(1, $this->worker()->pendingUnits());
        self::assertSame(14, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['vector']['Trust'], 'the old state answers meanwhile');

        (new ConfigManager())->set(ConfigManager::SENTIMENTS_EVALUATIONS_PER_PASS, 1);
        $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(0, $this->database->count('core_npc_sentiment_recalculation'), 'all cached: one pass replays everything');
        self::assertCount(2, $this->transport->bodies, 'settings do not change the questions, so nothing new is asked');
        self::assertSame(1, $this->database->count('core_npc_sentiment_snapshot'));
        $snapshot = NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia);
        self::assertSame([16 + 11, 2], [$snapshot['vector']['Trust'], $snapshot['evaluations']], 'round(2 * 8) then round(2 * 8 / sqrt 2)');

        // A job with new questions advances one request per pass and can be cancelled.
        $this->chain('c3', 3000, [[$this->lydia, null, 'New words.']]);
        $this->chain('c4', 4000, [[$this->lydia, null, 'More new words.']]);
        $this->database->connection->executeStatement('DELETE FROM tmp_sentiment_decision_cache');
        $editor->sentimentsRecalculation('playthrough', $key, 'POST', ['confirm' => true]);
        $this->worker()->run(new WorkerLimits(5, 60));
        $job = $editor->sentimentsRecalculation('playthrough', $key, 'GET', [])['recalculation'];
        self::assertSame([1, 1], [$job['evaluations'], $job['requests']]);
        self::assertTrue($editor->sentimentsRecalculation('playthrough', $key, 'DELETE', [])['cancelled']);
        self::assertSame(0, $this->database->count('core_npc_sentiment_recalculation'));
    }

    /** The detailed report is free from the cache, escapes the text and stops where the cache ends; asking fills the gap. */
    public function testDetailedReport(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
        $this->chain('c1', 1000, [[$this->lydia, null, 'Well met, <b>Thane</b> & friend.']]);
        $this->chain('c2', 2000, [[$this->lydia, null, 'Again.']]);
        $this->worker()->run(new WorkerLimits(5, 60));
        $editor = new EntityEditor(\Chim\Core\DbManager\Database::getEntityManager());
        $key = [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia, EntityEditor::SENTIMENTS_REPORT_PATH];
        try {
            $editor->sentimentsReport('playthrough', $key, 'GET', []);
            self::fail('a connector without a key is refused clearly');
        } catch (\Chim\Core\DbManager\Editor\EditError $error) {
            self::assertStringStartsWith('decision_connector_unusable', $error->getMessage());
        }
        $badge = $editor->create('api-badge', ['label' => 'Test', 'api_key' => 'sk-or-v1-test'])['id'];
        $this->database->connection->executeStatement('UPDATE core_llm_connector SET api_badge_id = ?', [$badge]);
        \Chim\Core\DbManager\Database::getEntityManager()->clear();
        $report = $editor->sentimentsReport('playthrough', $key, 'GET', []);
        self::assertSame([0, 0], [$report['uncached'], $report['requests']]);
        self::assertStringContainsString('Well met, &lt;b&gt;Thane&lt;/b&gt; &amp; friend.', $report['html']);
        self::assertStringNotContainsString('<b>Thane', $report['html']);
        self::assertStringContainsString('Lydia (#' . $this->lydia . ') → Varek', $report['html']);
        self::assertStringContainsString('Trust +8', $report['html']);
        self::assertCount(2, $this->transport->bodies, 'the report asked nothing');

        $this->chain('c3', 3000, [[$this->lydia, null, 'Not asked yet.']]);
        $report = $editor->sentimentsReport('playthrough', $key, 'GET', []);
        self::assertSame([1, 0], [$report['uncached'], $report['requests']]);
        self::assertStringContainsString('not in the cache yet', $report['html']);
        try {
            $editor->sentimentsReport('playthrough', $key, 'POST', []);
            self::fail('asking the model needs the confirmation');
        } catch (\Chim\Core\DbManager\Editor\EditError) {
        }

        // Asking (as the confirmed POST does, here with the test transport) evaluates the missing item.
        $driver = new DecisionModelDriver(new DriverSettings(driver: 'openrouterjson', url: DecisionModelDriver::DEFAULT_ENDPOINT,
            model: DecisionModelDriver::MODEL, apiKey: 'sk-or-v1-test'), $this->transport);
        $evaluator = new SentimentEvaluator($driver);
        $entry = SentimentReport::replay(WorkerDatabase::PLAYTHROUGH, $this->lydia, $evaluator, new SentimentParameters(),
            SentimentEngine::initialState(), null, 5);
        self::assertSame([null, 3, 1, 2], [$entry['stopped'], $entry['evaluations'], $evaluator->requests, $evaluator->cacheHits]);
    }

    /** Obsessed needs two confirming diary records within the last five; other attitudes still need two in a row. */
    public function testObsessedNeedsTwoOfFiveDiaryRecords(): void
    {
        // Each run has its own texts, so the reply cache does not answer one run with another's choices.
        $evidence = function (array $marked, string $label): array {
            $engine = new SentimentEngine(new SentimentEvaluator(new DecisionModelDriver(new DriverSettings(driver: 'openrouterjson',
                url: DecisionModelDriver::DEFAULT_ENDPOINT, model: DecisionModelDriver::MODEL, apiKey: 'sk-or-v1-test'), $this->transport)));
            $state = SentimentEngine::initialState();
            $found = [];
            for ($record = 1; $record <= max($marked); $record++) {
                $this->transport->choices = in_array($record, $marked, true) ? [SentimentQuestions::evidenceId('diary', $label) => 'present'] : [];
                $state = $engine->apply($state, ['kind' => 'reflection', 'thought' => false, 'text' => "{$label} diary record {$record} of run " . implode('-', $marked) . ' about Varek.',
                    'gamets' => $record * 100000, 'gametm' => 0, 'cursor' => ['type' => 'diary', 'id' => $record, 'gamets' => $record * 100000, 'gametm' => 0]],
                    'Lydia', 'Varek');
                if (in_array($label, array_column($state['evidence'], 'type'), true)) {
                    $found[] = $record;
                }
            }

            return $found;
        };

        self::assertSame([4], $evidence([1, 4], 'Obsessed'), 'records 1 and 4 are two in the last five');
        self::assertSame([], $evidence([1, 6], 'Obsessed'), 'record 1 has left the last five by record 6');
        self::assertSame([], $evidence([1, 3], 'Fanatical'), 'another attitude still needs two in a row');
        self::assertSame([4], $evidence([3, 4], 'Fanatical'));
    }

    /** The card and the report show the feelings at the last interaction beside the faded ones now (newest event of the save). */
    public function testFadeSinceLastInteraction(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
        $this->chain('c1', 1000, [[$this->lydia, null, 'Well met.']]);
        $this->worker()->run(new WorkerLimits(5, 60));
        $later = 1000 + 45 * WorldManager::GAMETS_PER_DAY;
        $this->chain('c2', $later, [[$this->faendal, $this->faendal, 'Alone in the woods.']]);
        $editor = new EntityEditor(\Chim\Core\DbManager\Database::getEntityManager());
        $answer = $editor->readPlayerSentiments('playthrough',
            [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia, EntityEditor::PLAYER_SENTIMENTS_PATH], []);
        $fade = $answer['fade'];
        self::assertSame([1000, $later, 45 * WorldManager::GAMETS_PER_DAY, '45 days', 50, 90.0],
            [$fade['last']['gamets'], $fade['now']['gamets'], $fade['elapsed_gamets'], $fade['elapsed'], $fade['faded_percent'], $fade['fade_days']]);
        self::assertGreaterThan(0, $fade['last']['vector']['Trust']);
        self::assertSame(\Chim\Managers\SentimentManager\SentimentRules::decay($fade['last']['vector'], 45 * WorldManager::GAMETS_PER_DAY), $fade['now']['vector']);
        self::assertSame($answer['vector'], $fade['now']['vector'], 'the card bars are the faded feelings');

        $badge = $editor->create('api-badge', ['label' => 'Test', 'api_key' => 'sk-or-v1-test'])['id'];
        $this->database->connection->executeStatement('UPDATE core_llm_connector SET api_badge_id = ?', [$badge]);
        \Chim\Core\DbManager\Database::getEntityManager()->clear();
        $report = $editor->sentimentsReport('playthrough', [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia,
            EntityEditor::SENTIMENTS_REPORT_PATH], 'GET', []);
        self::assertSame(0, $report['uncached']);
        self::assertStringContainsString('Fading Since The Last Interaction', $report['html']);
        self::assertStringContainsString('45 days later', $report['html']);
        self::assertStringContainsString('faded 50% of the way to zero', $report['html']);
        self::assertStringContainsString('<td class="n">Trust</td><td class="n">' . $fade['last']['vector']['Trust'] . '</td><td class="n">' . $fade['now']['vector']['Trust'] . '</td>', $report['html']);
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
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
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

    /**
     * Feelings between NPCs: learned only while either NPC has Learn Between NPCs on (its own, profile or Global; Sentiments
     * toward the player does not matter), from the bio seed, from a day before the newest event, from lines and diaries
     * that name the other, within their own budget.
     */
    public function testNpcToNpcLearning(): void
    {
        $config = new ConfigManager();
        // Sentiments toward the player off for both: it does not stop the pairs.
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, false);
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_ENABLED, false);
        $this->chain('n0', 1000, [[$this->lydia, $this->faendal, 'Too old to read.']]);
        $earliest = ContextEventDAO::findEarliestEvent(WorkerDatabase::PLAYTHROUGH);
        $seed = SentimentEngine::initialState($earliest);
        $seed['anchor'] = ['vector' => ['Trust' => 30] + SentimentClassifier::zeroVector(), 'gamets' => 1000];
        $seed['seed'] = ['name' => 'Faendal', 'relation' => 'friend', 'digest' => 'test'];
        NpcSentiment::replace(['playthrough_id' => WorkerDatabase::PLAYTHROUGH, 'source_character_id' => $this->lydia,
            'target_character_id' => $this->faendal, 'cursor_gamets' => 1000, 'cursor_gametm' => 0, 'cursor_event_id' => $earliest['id'],
            'cursor_diary_id' => null, 'state' => $seed, 'vector' => $seed['anchor']['vector'], 'labels' => [], 'evaluations' => 0]);
        $later = 1000 + 3 * WorldManager::GAMETS_PER_DAY;
        $this->chain('n1', $later, [[$this->lydia, $this->faendal, 'You hunt well, Faendal.'], [$this->faendal, $this->lydia, 'Thank you.']]);
        $this->diary($this->lydia, $later + 10, 'Faendal shared his arrows with me.');
        $this->diary($this->lydia, $later + 20, 'Faen is a word I do not know.');

        self::assertSame(0, $this->worker()->pendingUnits(), 'off by default');
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        self::assertSame(2, $this->worker()->pendingUnits(), 'both directions, though only Faendal has Learn Between NPCs on, and Global is off');
        $report = $this->worker()->run(new WorkerLimits(5, 60));
        self::assertSame(2, $report->unitsDone, implode('; ', $report->toArray(0)['errors'] ?? []));
        self::assertSame(0, $this->worker()->pendingUnits());

        $toFaendal = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        self::assertSame(['npc', 2, true, 'friend'], [$toFaendal['target_kind'], $toFaendal['evaluations'], $toFaendal['state']['learned'],
            $toFaendal['state']['seed']['relation']], 'the line and the diary that names Faendal, on top of the seed');
        self::assertGreaterThan(42, $toFaendal['vector']['Trust'], 'seed 30, then round(2 * 6) (NPC reaction strength) and more');
        self::assertFalse(SentimentSeeds::seedOnly($toFaendal['state']), 'the seed no longer replaces a learned pair');
        $toLydia = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->faendal, $this->lydia);
        self::assertSame([1, 12], [$toLydia['evaluations'], $toLydia['vector']['Trust']], 'round(2 * 6): the NPC reaction strength, not the player\'s 4');
        $sent = json_encode($this->transport->bodies, JSON_THROW_ON_ERROR);
        self::assertCount(3, $this->transport->bodies);
        self::assertStringNotContainsString('Too old to read.', $sent, 'older than the backfill day');
        self::assertStringContainsString('Faendal shared his arrows', $sent);
        self::assertStringNotContainsString('Faen is a word', $sent, 'a short name is not a mention');
        self::assertNull(NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia), 'nothing toward the player');
        self::assertSame(3, $this->database->count('core_llm_request_log', 'purpose = ?', [SentimentEvaluator::NPC_LOG_PURPOSE]));
        self::assertSame(0, $this->database->count('core_llm_request_log', 'purpose = ?', [SentimentEvaluator::LOG_PURPOSE]));

        // Their own hourly budget: used up, it stops the pairs and leaves the player's budget whole.
        $config->set(ConfigManager::SENTIMENTS_NPC_REQUESTS_PER_HOUR, 3);
        self::assertSame([0, 200], [SentimentWorker::remainingNpcBudget($config), SentimentWorker::remainingBudget($config)]);
        $this->chain('n2', $later + 100, [[$this->lydia, $this->faendal, 'Shall we hunt again?']]);
        self::assertSame('hourly_request_budget_used', $this->worker()->run(new WorkerLimits(5, 60))->toArray(0)['reason'] ?? null);
        $config->set(ConfigManager::SENTIMENTS_NPC_REQUESTS_PER_HOUR, 0);
        self::assertNull(SentimentWorker::remainingNpcBudget($config), '0 sets no limit');

        // With Learn Between NPCs off for both NPCs the pair waits, also when Global is on.
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_NPC_LEARNING, false);
        self::assertSame(0, $this->worker()->pendingUnits());
        $config->set(ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_NPC_LEARNING, false);
        self::assertSame(0, $this->worker()->pendingUnits(), 'each NPC\'s own Off wins over Global');
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
        self::assertSame(0, $this->worker()->pendingUnits(), 'Sentiments on does not make a pair learn');
    }

    /**
     * Learned feelings between NPCs reach the dialogue prompt (short, only learned pairs), the NPC page (learned, fade)
     * and have their own recalculation and detailed report.
     */
    public function testNpcToNpcPromptCardReportAndRecalculation(): void
    {
        $config = new ConfigManager();
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, false);
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_ENABLED, false);
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        $this->chain('p1', 1000, [[$this->lydia, $this->faendal, 'You hunt well, Faendal.']]);
        $this->worker()->run(new WorkerLimits(5, 60));
        $pair = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        self::assertSame([1, 12], [$pair['evaluations'], $pair['vector']['Trust']], 'round(2 * 6)');
        self::assertCount(1, $this->transport->bodies);

        // The prompt: nothing under the floor, then one short line; no line for a pair that was never learned.
        self::assertNull(SentimentManager::npcPromptBlock($config, WorkerDatabase::PLAYTHROUGH, $this->lydia, 1001, 'Lydia', [$this->faendal]),
            'feelings of 12 are under the floor of 15 and there is no label');
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_PROMPT_MIN_FEELING, 0);
        $line = (string) SentimentManager::npcPromptBlock(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, 1001, 'Lydia', [$this->faendal, $this->lydia]);
        self::assertStringStartsWith("Lydia's feelings toward others here", $line);
        self::assertStringContainsString('Faendal: ', $line);
        self::assertStringContainsString('trust 12/100', $line);
        self::assertSame(3, substr_count($line, '/100'), 'at most three feelings per NPC');
        $stranger = $this->database->addNpc('Sven');
        self::assertNull(SentimentManager::npcPromptBlock(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, 1001, 'Lydia', [$stranger]));

        // The NPC page: the learned pair with its fade and no job.
        $editor = new EntityEditor(\Chim\Core\DbManager\Database::getEntityManager());
        $answer = $editor->readPlayerSentiments('playthrough',
            [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia, EntityEditor::PLAYER_SENTIMENTS_PATH], []);
        self::assertFalse($answer['npc_learning'], 'off for Lydia herself; the pair learns through Faendal');
        $row = $answer['toward_npcs'][0];
        self::assertSame([$this->faendal, true, false, true, 1, 12, null], [$row['target_character_id'], $row['learned'], $row['seeded'],
            $row['enabled'], $row['evaluations'], $row['vector']['Trust'], $row['recalculation']]);
        self::assertSame(12, $row['fade']['last']['vector']['Trust']);

        // Recalculation of the pair: estimate, queue, replay from the cache with the new settings, replace the snapshots.
        $key = [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia, EntityEditor::NPC_SENTIMENTS_PATH,
            (string) $this->faendal, EntityEditor::NPC_SENTIMENTS_RECALCULATION_PATH];
        $estimate = $editor->sentimentsRecalculation('playthrough', $key, 'GET', []);
        self::assertSame([1, true, null], [$estimate['estimated_evaluations'], $estimate['complete'], $estimate['recalculation']]);
        // The player's reaction strength does not touch the pair; the NPC one does.
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_REACTION_STRENGTH, 1.0);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_NPC_REACTION_STRENGTH, 8.0);
        $editor->sentimentsRecalculation('playthrough', $key, 'POST', ['confirm' => true]);
        self::assertSame(1, $this->worker()->pendingUnits(), 'the job, not also the ordinary pair');
        self::assertNull(\Chim\Managers\SentimentManager\SentimentRecalculation::status(WorkerDatabase::PLAYTHROUGH, $this->lydia), 'nothing toward the player was queued');
        // Ordinary learning toward the player waits behind the recalculation: the supervisor runs one unit at a time.
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_ENABLED, true);
        $this->chain('p2', 1100, [[null, $this->faendal, 'Good hunting today?'], [$this->faendal, null, 'The best in weeks.']]);
        $this->worker()->run(new WorkerLimits(1, 60));
        self::assertSame(0, $this->database->count('core_npc_sentiment_recalculation'), 'the recalculation went first');
        self::assertNull(NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->faendal));
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_ENABLED, false);
        self::assertSame(0, $this->database->count('core_npc_sentiment_recalculation'));
        self::assertCount(1, $this->transport->bodies, 'answered from the cache');
        $pair = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        self::assertSame([16, true], [$pair['vector']['Trust'], $pair['state']['learned']], 'round(2 * 8)');
        self::assertSame(1, $this->database->count('core_npc_sentiment_snapshot', 'source_character_id = ? AND target_character_id = ?', [$this->lydia, $this->faendal]));
        self::assertSame(0, $this->worker()->pendingUnits());

        // The detailed report of the pair, from the cache.
        $badge = $editor->create('api-badge', ['label' => 'Test', 'api_key' => 'sk-or-v1-test'])['id'];
        $this->database->connection->executeStatement('UPDATE core_llm_connector SET api_badge_id = ?', [$badge]);
        \Chim\Core\DbManager\Database::getEntityManager()->clear();
        $report = $editor->sentimentsReport('playthrough', [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia,
            EntityEditor::NPC_SENTIMENTS_PATH, (string) $this->faendal, EntityEditor::NPC_SENTIMENTS_REPORT_PATH], 'GET', []);
        self::assertSame(0, $report['uncached']);
        self::assertStringContainsString('Lydia (#' . $this->lydia . ') → Faendal', $report['html']);
        self::assertStringContainsString('You hunt well, Faendal.', $report['html']);

        // A pair that does not learn cannot be queued; a pair of one NPC with itself is refused.
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_NPC_LEARNING, false);
        foreach ([$key, [...array_slice($key, 0, 4), (string) $this->lydia, $key[5]]] as $refused) {
            try {
                $editor->sentimentsRecalculation('playthrough', $refused, 'POST', ['confirm' => true]);
                self::fail('refused');
            } catch (\Chim\Core\DbManager\Editor\EditError) {
            }
        }
        self::assertNull(SentimentManager::npcPromptBlock(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, 1001, 'Lydia', [$this->faendal]),
            'Learn Between NPCs off for both: the prompt leaves the pair out');
    }

    /**
     * Kinship between NPCs: the NPC -> NPC requests (and only they) ask the strict kinship question; an explicit answer
     * is Familial evidence named by the kinship, shown on the page, in the prompt and the report; a seed's Familial
     * record is kept, not doubled.
     */
    public function testNpcKinshipEvidence(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_ENABLED, false);
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_PROMPT_MIN_FEELING, 0);
        // Faendal -> Lydia starts from a bio seed that already says they are family.
        $this->chain('k0', 1000, [[null, $this->lydia, 'Hello, Lydia.'], [$this->lydia, null, 'Well met, my Thane.']]);
        $earliest = ContextEventDAO::findEarliestEvent(WorkerDatabase::PLAYTHROUGH);
        $seed = SentimentEngine::initialState($earliest);
        $seed['anchor'] = ['vector' => ['Love' => 50] + SentimentClassifier::zeroVector(), 'gamets' => 1000];
        $seed['evidence'] = [['type' => 'Familial', 'source' => 'Context', 'evidence' => 'Bio: Faendal and Lydia grew up together as siblings.', 'strength' => 60]];
        $seed['seed'] = ['name' => 'Lydia', 'relation' => 'sister', 'digest' => 'test'];
        NpcSentiment::replace(['playthrough_id' => WorkerDatabase::PLAYTHROUGH, 'source_character_id' => $this->faendal,
            'target_character_id' => $this->lydia, 'cursor_gamets' => 1000, 'cursor_gametm' => 0, 'cursor_event_id' => $earliest['id'],
            'cursor_diary_id' => null, 'state' => $seed, 'vector' => $seed['anchor']['vector'], 'labels' => [], 'evaluations' => 0]);
        $this->chain('k1', 1100, [[$this->lydia, $this->faendal, 'Brother, mother asked us both home for supper.'], [$this->faendal, $this->lydia, 'Tell her we will come, sister.']]);
        $this->transport->choices = [SentimentQuestions::KINSHIP_ID => 'sibling'];
        $this->worker()->run(new WorkerLimits(5, 60));

        $toPlayer = array_values(array_filter($this->transport->bodies, static fn (array $body): bool => $body['state']['listener'] === 'Varek'));
        $toNpc = array_values(array_filter($this->transport->bodies, static fn (array $body): bool => $body['state']['listener'] !== 'Varek'));
        self::assertNotEmpty($toPlayer);
        self::assertCount(2, $toNpc, 'Lydia -> Faendal and Faendal -> Lydia');
        foreach ($toPlayer as $body) {
            self::assertArrayNotHasKey(SentimentQuestions::KINSHIP_ID, $body['questions'], 'player requests are unchanged, so their cache stays valid');
        }
        foreach ($toNpc as $body) {
            self::assertStringContainsString('Figurative kinship does not count', $body['questions'][SentimentQuestions::KINSHIP_ID]['instructions']);
        }

        $pair = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        $familial = array_values(array_filter($pair['state']['evidence'], static fn (array $record): bool => $record['type'] === 'Familial'));
        self::assertSame(['sibling', 'dialogue'], [$familial[0]['kinship'], $familial[0]['origin']]);
        $labels = array_column(SentimentEngine::labelsAt($pair['state'], 1200), 'displayName', 'type');
        self::assertSame('Sibling Of', $labels['Familial']);
        $line = (string) SentimentManager::npcPromptBlock(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, 1200, 'Lydia', [$this->faendal]);
        self::assertStringContainsString('Faendal: Sibling Of (Familial)', $line);
        self::assertStringContainsString('Sibling Of (Familial)', SentimentReport::labelText(SentimentEngine::labelsAt($pair['state'], 1200), false));

        // The seeded pair keeps its one Familial record, now with the kinship.
        $back = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->faendal, $this->lydia);
        $records = array_values(array_filter($back['state']['evidence'], static fn (array $record): bool => $record['type'] === 'Familial'));
        self::assertCount(1, $records);
        self::assertSame(['Bio: Faendal and Lydia grew up together as siblings.', 'sibling'], [$records[0]['evidence'], $records[0]['kinship']]);

        // The editor card lists it without evidence text.
        $answer = (new EntityEditor(\Chim\Core\DbManager\Database::getEntityManager()))->readPlayerSentiments('playthrough',
            [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia, EntityEditor::PLAYER_SENTIMENTS_PATH], []);
        $row = array_values(array_filter($answer['toward_npcs'], fn (array $row): bool => $row['target_character_id'] === $this->faendal))[0];
        $label = array_values(array_filter($row['labels'], static fn (array $label): bool => $label['type'] === 'Familial'))[0];
        self::assertSame('Sibling Of', $label['displayName']);
        self::assertArrayNotHasKey('evidence', $label);

        // None, the default (and the dry-run answer), records nothing.
        $this->transport->choices = [];
        $this->chain('k2', 1300, [[$this->lydia, $this->faendal, 'You are like a brother to me.']]);
        $this->worker()->run(new WorkerLimits(5, 60));
        $pair = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        self::assertSame(2, $pair['evaluations']);
        self::assertCount(1, array_filter($pair['state']['evidence'], static fn (array $record): bool => $record['type'] === 'Familial'));
        $this->expectException(\InvalidArgumentException::class);
        SentimentQuestions::kinshipFrom([]);
    }

    /**
     * A blood or family tie blocks romance between two NPCs: Desire stays 0 (also what was there before) and no romantic
     * label shows; the requests of the pair carry the tie, also when only the other direction knows it; a spouse blocks
     * nothing; requests toward the player never carry it.
     */
    public function testKinshipBlocksRomance(): void
    {
        self::assertSame(['sibling', 'parent', 'child', null, 'relative', 'spouse', 'relative', null],
            array_map(static fn (string $text): ?string => \Chim\Managers\SentimentManager\SentimentKinship::fromText($text, true),
                ['sister', 'Father', 'daughter', 'shield-brother', 'brother-in-law', 'husband', 'cousin', 'friend']));
        self::assertSame('relative', \Chim\Managers\SentimentManager\SentimentKinship::fromText('He is her father.', false), 'a text gives no direction');
        self::assertSame(['Desire' => 30], \Chim\Managers\SentimentManager\SentimentKinship::vector(['Desire' => 30], 'spouse'), 'a spouse blocks nothing');
        self::assertSame('family', \Chim\Managers\SentimentManager\SentimentKinship::own(['evidence' => [['type' => 'Familial', 'evidence' => 'They are kin.']]]),
            'a Familial record that names no tie blocks nothing');

        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, true);
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_PROMPT_MIN_FEELING, 0);
        $this->transport = new SentimentTransport(['desire' => 4.0, 'love' => 4.0, 'affection' => 4.0]);
        // Faendal's bio says Lydia is his sister, with some Desire already in the seed; Lydia -> Faendal has no seed.
        $this->chain('r0', 1000, [[null, $this->lydia, 'Hello, Lydia.'], [$this->lydia, null, 'You look well, my Thane.']]);
        $earliest = ContextEventDAO::findEarliestEvent(WorkerDatabase::PLAYTHROUGH);
        $seed = SentimentEngine::initialState($earliest);
        $seed['anchor'] = ['vector' => ['Love' => 50, 'Desire' => 40] + SentimentClassifier::zeroVector(), 'gamets' => 1000];
        $seed['seed'] = ['name' => 'Lydia', 'relation' => 'sister', 'digest' => 'test'];
        NpcSentiment::replace(['playthrough_id' => WorkerDatabase::PLAYTHROUGH, 'source_character_id' => $this->faendal,
            'target_character_id' => $this->lydia, 'cursor_gamets' => 1000, 'cursor_gametm' => 0, 'cursor_event_id' => $earliest['id'],
            'cursor_diary_id' => null, 'state' => $seed, 'vector' => $seed['anchor']['vector'], 'labels' => [], 'evaluations' => 0]);
        $seeded = SentimentManager::currentTowardNpc(WorkerDatabase::PLAYTHROUGH, $this->faendal, $this->lydia, 1000);
        self::assertSame([0, 50, 'sibling'], [$seeded['vector']['Desire'], $seeded['vector']['Love'], $seeded['kinship']], 'read with the tie, before any learning');

        $this->chain('r1', 1100, [[$this->lydia, $this->faendal, 'I missed you so much.'], [$this->faendal, $this->lydia, 'And I you, dear one.']]);
        $this->worker()->run(new WorkerLimits(5, 60));

        $byListener = [];
        foreach ($this->transport->bodies as $body) {
            $byListener[$body['state']['speaker'] . '>' . $body['state']['listener']] = $body['state'];
        }
        self::assertArrayNotHasKey('known_relationship', $byListener['Lydia>Varek'], 'the player\'s requests are unchanged');
        self::assertStringStartsWith("Lydia is Faendal's sibling", $byListener['Faendal>Lydia']['known_relationship']);
        self::assertStringStartsWith("Faendal is Lydia's sibling", $byListener['Lydia>Faendal']['known_relationship'], 'known from the other direction only');
        self::assertStringContainsString('never read it as romantic', $byListener['Lydia>Faendal']['known_relationship']);

        self::assertGreaterThan(0, NpcSentiment::latestTowardPlayer(WorkerDatabase::PLAYTHROUGH, $this->lydia)['vector']['Desire'], 'nothing changes toward the player');
        foreach ([[$this->faendal, $this->lydia], [$this->lydia, $this->faendal]] as [$source, $target]) {
            $pair = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $source, $target);
            self::assertSame(0, $pair['vector']['Desire']);
            self::assertSame(0, $pair['state']['anchor']['vector']['Desire'], 'blocked when applied, not only when read');
            self::assertGreaterThan(0, $pair['vector']['Love'], 'family love stays');
            self::assertSame([], array_intersect(array_column($pair['labels'], 'type'), \Chim\Managers\SentimentManager\SentimentKinship::ROMANTIC_LABELS));
            self::assertSame('Sibling Of', array_column($pair['labels'], 'displayName', 'type')['Familial'] ?? null);
        }
        $lydiaState = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal)['state'];
        self::assertNotContains('Familial', array_column($lydiaState['evidence'], 'type'), 'nothing was written into Lydia\'s state from Faendal\'s');

        $line = (string) SentimentManager::npcPromptBlock(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, 1200, 'Lydia', [$this->faendal]);
        self::assertStringContainsString('Faendal: Sibling Of (Familial)', $line);
        self::assertStringNotContainsString('desire', $line);
        $answer = (new EntityEditor(\Chim\Core\DbManager\Database::getEntityManager()))->readPlayerSentiments('playthrough',
            [WorkerDatabase::PLAYTHROUGH, EntityEditor::SENTIMENTS_PATH, (string) $this->lydia, EntityEditor::PLAYER_SENTIMENTS_PATH], []);
        $row = array_values(array_filter($answer['toward_npcs'], fn (array $row): bool => $row['target_character_id'] === $this->faendal))[0];
        self::assertSame(['sibling', 0], [$row['kinship'], $row['vector']['Desire']]);
        $entry = SentimentReport::replay(WorkerDatabase::PLAYTHROUGH, $this->lydia, new SentimentEvaluator(new DecisionModelDriver(new DriverSettings(driver: 'openrouterjson',
            url: DecisionModelDriver::DEFAULT_ENDPOINT, model: DecisionModelDriver::MODEL, apiKey: 'sk-or-v1-test'), $this->transport)), new SentimentParameters(),
            SentimentWorker::pairStartState(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal), null, null, null, null, null, $this->faendal);
        self::assertSame(0, $entry['vector']['Desire']);
        self::assertStringContainsString('Sibling Of (Familial)', SentimentReport::labelText($entry['labels'], false));
    }

    /**
     * NPCs registered before their seeds were written (no seed rows): the bio seeds still give the tie, so a father and
     * daughter learn from their seeds, Desire stays 0 and their requests carry the tie.
     */
    public function testKinshipFromSeedsWithoutSeedRows(): void
    {
        $zero = array_fill_keys(SentimentClassifier::DIMENSIONS, 0);
        $seed = static fn (string $name, string $relation, string $word): string => json_encode(['format' => 'chim-sentiment-seed-1', 'targets' => [$name => [
            'kind' => 'npc', 'vector' => ['Love' => 65, 'Affection' => 65] + $zero, 'relation' => $relation,
            'evidence' => [['type' => 'Familial', 'source' => 'Context', 'evidence' => $word, 'strength' => 70]]]]], JSON_THROW_ON_ERROR);
        $this->database->connection->update('core_npc', ['sentiments' => $seed('Faendal', 'father', 'father')], ['character_id' => $this->lydia]);
        $this->database->connection->update('core_npc', ['sentiments' => $seed('Lydia', 'daughter', 'daughter')], ['character_id' => $this->faendal]);
        self::assertSame(['parent', 'child'], [SentimentManager::seedKinship($this->lydia, $this->faendal), SentimentManager::seedKinship($this->faendal, $this->lydia)]);

        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        $this->transport = new SentimentTransport(['desire' => 4.0, 'love' => 4.0]);
        $this->chain('r0', 1000, [[null, $this->lydia, 'Hello, Lydia.'], [$this->lydia, null, 'Greetings.']]);
        $this->chain('r1', 1100, [[$this->lydia, $this->faendal, 'Good morning, how did you sleep?'], [$this->faendal, $this->lydia, 'Well enough, thank you.']]);
        self::assertSame(0, $this->database->count('core_npc_sentiment_snapshot'), 'no seed rows');
        $this->worker()->run(new WorkerLimits(5, 60));

        $byPair = [];
        foreach ($this->transport->bodies as $body) {
            $byPair[$body['state']['speaker'] . '>' . $body['state']['listener']] = $body['state'];
        }
        self::assertStringStartsWith("Faendal is Lydia's parent", $byPair['Lydia>Faendal']['known_relationship']);
        self::assertStringStartsWith("Lydia is Faendal's child", $byPair['Faendal>Lydia']['known_relationship']);
        foreach ([[$this->lydia, $this->faendal, 'Child Of'], [$this->faendal, $this->lydia, 'Parent Of']] as [$source, $target, $name]) {
            $pair = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $source, $target);
            self::assertSame(0, $pair['vector']['Desire']);
            self::assertGreaterThanOrEqual(65, $pair['vector']['Love'], 'learned on top of the seed');
            self::assertSame($name, array_column($pair['labels'], 'displayName', 'type')['Familial'] ?? null);
            self::assertIsArray($pair['state']['origin']['seed'] ?? null, 'started from the seed');
        }

        // A pair that learned before its seed was read (no origin): its recalculation and report start from the seed.
        $this->database->connection->executeStatement("UPDATE core_npc_sentiment_snapshot SET state = (state::jsonb - 'origin' - 'seed')::json");
        $start = SentimentWorker::pairStartState(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        self::assertSame([65, 'father'], [$start['anchor']['vector']['Love'], $start['seed']['relation']]);
        $entry = SentimentReport::replay(WorkerDatabase::PLAYTHROUGH, $this->lydia, new SentimentEvaluator(new DecisionModelDriver(new DriverSettings(driver: 'openrouterjson',
            url: DecisionModelDriver::DEFAULT_ENDPOINT, model: DecisionModelDriver::MODEL, apiKey: 'sk-or-v1-test'), $this->transport)), new SentimentParameters(),
            $start, null, null, null, null, null, $this->faendal);
        $html = SentimentReport::html([$entry], 'Faendal', []);
        self::assertStringContainsString('From the bio seed (relation: father): Love 65, Affection 65.', $html);
        self::assertStringContainsString('Child Of', $html);
    }

    /**
     * A Background Life talk teaches the pair in both directions: each NPC is evaluated once, on its own lines, with the
     * other's lines as context, though the event marks both as speakers.
     */
    public function testBglTalkTeachesBothDirections(): void
    {
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, false);
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_ENABLED, false);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        $this->chain('b0', 900, [[null, $this->lydia, 'Hello.']]);
        $person = fn (int $id, string $name): array => ['character_id' => $id, 'name' => $name, 'plugin' => 'Skyrim.esm', 'refid' => '00000001'];
        \Chim\Managers\BglManager\BglConversation::store(WorkerDatabase::PLAYTHROUGH, $this->lydia, $person($this->lydia, 'Lydia'), $person($this->faendal, 'Faendal'),
            ['gamets' => 1000, 'gametm' => 0, 'place' => 'Whiterun', 'location_id' => null],
            ['lines' => [['speaker' => 'Lydia', 'text' => 'You hunt well, Faendal.'], ['speaker' => 'Faendal', 'text' => 'Thank you, Lydia.'],
                ['speaker' => 'Lydia', 'text' => 'Teach me one day?']], 'summary' => 'They talked about hunting.'],
            \Chim\Managers\BglManager\BglConversation::STAY);
        $this->database->connection->executeStatement("UPDATE core_context_event SET recorded_at = now() - interval '1 hour' WHERE event_type = 'bgl.conversation'");
        self::assertEqualsCanonicalizing([[$this->faendal, $this->lydia], [$this->lydia, $this->faendal]],
            \Chim\Core\DbManager\Dao\ContextEventDAO::findNpcConversationPairs(WorkerDatabase::PLAYTHROUGH, 100));

        $this->worker()->run(new WorkerLimits(5, 60));
        $talk = static fn (array $bodies): array => array_values(array_filter($bodies,
            static fn (array $body): bool => str_contains((string) ($body['state']['dialogue'] ?? ''), 'hunt well') || ($body['state']['dialogue'] ?? '') === 'Thank you, Lydia.'));
        $said = [];
        foreach ($talk($this->transport->bodies) as $body) {
            $said[$body['state']['speaker']] = [$body['state']['listener'], $body['state']['dialogue']];
        }
        ksort($said);
        self::assertSame(['Faendal' => ['Lydia', 'Thank you, Lydia.'], 'Lydia' => ['Faendal', "You hunt well, Faendal.\nTeach me one day?"]], $said);
        self::assertCount(2, $talk($this->transport->bodies), 'one evaluation per direction');
        self::assertSame(1, \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal)['evaluations']);
        self::assertSame(1, \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->faendal, $this->lydia)['evaluations']);
        $this->worker()->run(new WorkerLimits(5, 60));
        self::assertCount(2, $talk($this->transport->bodies), 'not again');
    }

    /**
     * A Background Life talk starts the pair at once (seedPair()), both directions, from the game's family record when
     * there is no bio seed; the bio seed sweep keeps that row; a changed record refreshes it; a bio seed replaces it;
     * learned or switched-off pairs are left alone.
     */
    public function testSeedPairAfterTalk(): void
    {
        $seeds = \Chim\Managers\SentimentManager\SentimentSeeds::class;
        $this->database->connection->executeStatement("INSERT INTO core_game_files (canonical_name, reported_name, is_light, compile_index, small_file_compile_index, partial_index, formid_prefix, updated_at) "
            . "VALUES ('skyrim.esm', 'Skyrim.esm', false, 0, 0, 0, '00', CURRENT_TIMESTAMP) ON CONFLICT DO NOTHING");
        $this->database->connection->executeStatement("UPDATE core_npc_actor SET base_plugin = 'skyrim.esm', base_formid = '0001A69A' WHERE character_id = ?", [$this->faendal]);
        $this->database->connection->executeStatement("UPDATE core_npc_actor SET base_plugin = 'skyrim.esm', base_formid = '0001A69B' WHERE character_id = ?", [$this->lydia]);
        $store = fn (int $rank) => \Chim\Core\DbManager\Dao\NpcSentimentDAO::storeGameRelationships($this->lydia,
            [['plugin' => 'Skyrim.esm', 'formid' => '0001a69a', 'name' => 'Faendal', 'role' => 'parent', 'label' => 'Father', 'family' => true, 'rank' => $rank]]);
        \Chim\Core\DbManager\Dao\NpcSentimentDAO::storeGameRelationships($this->faendal, []);
        $store(3);
        $this->chain('t0', 1000, [[null, $this->lydia, 'Hello.']]);
        $config = static fn (): ConfigManager => new ConfigManager();

        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_ENABLED, false);
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_ENABLED, false);
        self::assertSame(0, $seeds::seedPair($config(), WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal), 'both switches off');
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        $this->database->setNpcSetting($this->faendal, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        self::assertSame(2, $seeds::seedPair($config(), WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal));
        $lydia = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        $faendal = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->faendal, $this->lydia);
        self::assertSame(['game', 70, 0], [$lydia['state']['seed']['source'], $lydia['vector']['Love'], $lydia['evaluations']]);
        self::assertSame(['child', 70], [\Chim\Managers\SentimentManager\SentimentKinship::own($faendal['state']), $faendal['vector']['Love']]);
        self::assertSame(0, $seeds::seedPair($config(), WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal), 'nothing changed');

        // The bio sweep keeps a game start; a changed record refreshes it on the next talk.
        $seeds::seed($config(), WorkerDatabase::PLAYTHROUGH, $this->lydia);
        self::assertNotNull(\Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal));
        $store(4);
        self::assertSame(2, $seeds::seedPair($config(), WorkerDatabase::PLAYTHROUGH, $this->faendal, $this->lydia));
        self::assertSame(75, \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal)['vector']['Love']);

        // A bio seed naming the other NPC replaces the game start.
        $this->database->connection->update('core_npc', ['sentiments' => json_encode(['format' => 'chim-sentiment-seed-1', 'targets' => ['Faendal' => [
            'kind' => 'npc', 'vector' => ['Love' => 20] + array_fill_keys(SentimentClassifier::DIMENSIONS, 0), 'relation' => 'friend', 'evidence' => []]]])], ['character_id' => $this->lydia]);
        $seeds::seed($config(), WorkerDatabase::PLAYTHROUGH, $this->lydia);
        $bio = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        self::assertSame([20, null], [$bio['vector']['Love'], $bio['state']['seed']['source'] ?? null]);
        self::assertSame(0, $seeds::seedPair($config(), WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal), 'a bio start is no game start to refresh');
    }

    /**
     * No bio seed: the game's relationship records start the pair. Adrianne's record names Proventus as "Father"
     * (rank 3, family); her start is warm with the tie, his is read from her record inverted; a negative rank keeps
     * the tie and starts no feeling; a relationship that is no family one starts nothing.
     */
    public function testGameRelationshipStart(): void
    {
        $this->database->connection->executeStatement("INSERT INTO core_game_files (canonical_name, reported_name, is_light, compile_index, small_file_compile_index, partial_index, formid_prefix, updated_at) "
            . "VALUES ('skyrim.esm', 'Skyrim.esm', false, 0, 0, 0, '00', CURRENT_TIMESTAMP) ON CONFLICT DO NOTHING");
        $this->database->connection->executeStatement("UPDATE core_npc_actor SET base_plugin = 'skyrim.esm', base_formid = '0001A69A' WHERE character_id = ?", [$this->faendal]);
        $this->database->connection->executeStatement("UPDATE core_npc_actor SET base_plugin = 'skyrim.esm', base_formid = '0001A69B' WHERE character_id = ?", [$this->lydia]);
        $store = fn (int $rank, bool $family = true, string $label = 'Father') => \Chim\Core\DbManager\Dao\NpcSentimentDAO::storeGameRelationships($this->lydia,
            [['plugin' => 'Skyrim.esm', 'formid' => '0001a69a', 'name' => 'Faendal', 'role' => 'parent', 'label' => $label, 'family' => $family, 'rank' => $rank]]);
        $store(3);
        $this->chain('r0', 1000, [[$this->lydia, $this->faendal, 'Good morning, father.'], [$this->faendal, $this->lydia, 'Good morning.']]);

        $lydia = \Chim\Managers\SentimentManager\SentimentSeeds::startOf(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        self::assertSame(['game', 'father', 3], [$lydia['state']['seed']['source'], $lydia['state']['seed']['relation'], $lydia['state']['seed']['rank']]);
        self::assertSame([70, 70, 0], [$lydia['vector']['Love'], $lydia['vector']['Affection'], $lydia['vector']['Desire']]);
        self::assertSame('parent', \Chim\Managers\SentimentManager\SentimentKinship::own($lydia['state']));
        $faendal = \Chim\Managers\SentimentManager\SentimentSeeds::startOf(WorkerDatabase::PLAYTHROUGH, $this->faendal, $this->lydia);
        self::assertSame(['child', 70], [\Chim\Managers\SentimentManager\SentimentKinship::own($faendal['state']), $faendal['vector']['Love']], 'read from her record');

        // The bio wins when it names the other NPC.
        $this->database->connection->update('core_npc', ['sentiments' => json_encode(['format' => 'chim-sentiment-seed-1', 'targets' => ['Faendal' => [
            'kind' => 'npc', 'vector' => ['Love' => 20] + array_fill_keys(SentimentClassifier::DIMENSIONS, 0), 'relation' => 'friend', 'evidence' => []]]])], ['character_id' => $this->lydia]);
        self::assertSame([20, null], [($bio = \Chim\Managers\SentimentManager\SentimentSeeds::startOf(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal))['vector']['Love'], $bio['state']['seed']['source'] ?? null]);
        $this->database->connection->update('core_npc', ['sentiments' => null], ['character_id' => $this->lydia]);

        $store(-2);
        $cold = \Chim\Managers\SentimentManager\SentimentSeeds::startOf(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        self::assertSame([0, 0, 'parent'], [$cold['vector']['Love'], $cold['vector']['Affection'], \Chim\Managers\SentimentManager\SentimentKinship::own($cold['state'])]);
        $store(4, false, 'Jarl');
        self::assertNull(\Chim\Managers\SentimentManager\SentimentSeeds::startOf(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal));
        self::assertNull(SentimentManager::inverseKinship(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal));

        // Learned from the game's start; the report says where it starts.
        $store(3);
        $this->database->setNpcSetting($this->lydia, ConfigManager::SENTIMENTS_NPC_LEARNING, true);
        $this->worker()->run(new WorkerLimits(5, 60));
        $pair = \Chim\Core\DbManager\Dao\NpcSentimentDAO::latest(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
        self::assertGreaterThanOrEqual(70, $pair['vector']['Love']);
        self::assertSame('Child Of', array_column($pair['labels'], 'displayName', 'type')['Familial'] ?? null);
        $entry = SentimentReport::replay(WorkerDatabase::PLAYTHROUGH, $this->lydia, new SentimentEvaluator(new DecisionModelDriver(new DriverSettings(driver: 'openrouterjson',
            url: DecisionModelDriver::DEFAULT_ENDPOINT, model: DecisionModelDriver::MODEL, apiKey: 'sk-or-v1-test'), $this->transport)), new SentimentParameters(),
            SentimentWorker::pairStartState(new ConfigManager(), WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal), null, null, null, null, null, $this->faendal);
        self::assertStringContainsString('From the game&#039;s relationship record (rank 3) (relation: father): Love 70, Affection 70', SentimentReport::html([$entry], 'Faendal', []));
    }

    /**
     * Nothing stored: the start asks the game (npc.relationships.get) by the NPC's base record and stores the answer, so
     * a later read works without the game; a failed ask is no "no relationship" and is asked again later; page reads
     * never ask.
     */
    public function testGameRelationshipsAskedFromTheGame(): void
    {
        $games = \Chim\Managers\SentimentManager\SentimentGameRelationships::class;
        $this->database->connection->executeStatement("INSERT INTO core_game_files (canonical_name, reported_name, is_light, compile_index, small_file_compile_index, partial_index, formid_prefix, updated_at) "
            . "VALUES ('skyrim.esm', 'Skyrim.esm', false, 0, 0, 0, '00', CURRENT_TIMESTAMP) ON CONFLICT DO NOTHING");
        $this->database->connection->executeStatement("UPDATE core_npc_actor SET base_plugin = 'skyrim.esm', base_formid = '00013BBA' WHERE character_id = ?", [$this->faendal]);
        $this->database->connection->executeStatement("UPDATE core_npc_actor SET base_plugin = 'skyrim.esm', base_formid = '00013BB9' WHERE character_id = ?", [$this->lydia]);
        $this->chain('r0', 1000, [[$this->lydia, $this->faendal, 'Good morning, father.'], [$this->faendal, $this->lydia, 'Good morning.']]);
        $calls = [];
        $games::forgetFailures();
        $games::$call = static function (string $method, array $params, int $timeoutMs) use (&$calls): array {
            $calls[] = [$method, $params];
            throw new \Chim\Managers\GameRpc\GameNotConnectedException('no_game_client');
        };
        try {
            self::assertNull(SentimentManager::inverseKinship(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal));
            self::assertSame([], $calls, 'page reads never ask the game');
            self::assertNull(\Chim\Managers\SentimentManager\SentimentSeeds::startOf(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal));
            self::assertSame([['npc.relationships.get', ['plugin' => 'skyrim.esm', 'base_formid' => '00013BB9']], ['npc.relationships.get', ['plugin' => 'skyrim.esm', 'base_formid' => '00013BBA']]], $calls);
            self::assertNull($this->database->connection->fetchOne("SELECT extended_data -> 'relationships' FROM core_npc WHERE character_id = ?", [$this->lydia]),
                'a failed ask stores nothing');
            self::assertTrue($games::unknown($this->lydia, $this->faendal), 'the report says the game has not answered');
            \Chim\Managers\SentimentManager\SentimentSeeds::startOf(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
            self::assertCount(2, $calls, 'not asked again right away');

            $games::forgetFailures();
            $calls = [];
            $games::$call = static function (string $method, array $params, int $timeoutMs) use (&$calls): array {
                $calls[] = $params['base_formid'];
                return $params['base_formid'] === '00013BB9'
                    ? ['base_rid' => '00013BB9', 'relationships' => [['rid' => '00013BBA', 'plugin' => 'Skyrim.esm', 'name' => 'Faendal', 'role' => 'parent', 'label' => 'Father', 'family' => true, 'rank' => 3]]]
                    : ['base_rid' => '00013BBA', 'relationships' => []];
            };
            $start = \Chim\Managers\SentimentManager\SentimentSeeds::startOf(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal);
            self::assertSame(['game', 'parent', 70], [$start['state']['seed']['source'], \Chim\Managers\SentimentManager\SentimentKinship::own($start['state']), $start['vector']['Love']]);

            $games::$call = static fn (): array => throw new \RuntimeException('the game is closed');
            $games::forgetFailures();
            self::assertSame('child', \Chim\Managers\SentimentManager\SentimentKinship::own(
                \Chim\Managers\SentimentManager\SentimentSeeds::startOf(WorkerDatabase::PLAYTHROUGH, $this->faendal, $this->lydia)['state']), 'stored: works without the game');
            self::assertFalse($games::unknown($this->lydia, $this->faendal), 'an empty list stored is known');
            self::assertSame('parent', SentimentManager::inverseKinship(WorkerDatabase::PLAYTHROUGH, $this->lydia, $this->faendal));
        } finally {
            $games::$call = null;
            $games::forgetFailures();
        }
    }

    /** npc.add reads npc.relationships and leaves out entries it cannot use. */
    public function testRegistrationReadsRelationships(): void
    {
        $request = \Chim\Managers\NpcRegistration\NpcRegistrationRequest::fromArray(['rid' => '0001A69B', 'plugin' => 'Skyrim.esm', 'name' => 'Adrianne Avenicci',
            'relationships' => [
                ['rid' => '0001A69A', 'plugin' => 'Skyrim.esm', 'name' => 'Proventus Avenicci', 'role' => 'parent', 'label' => 'Father', 'family' => true, 'rank' => 3],
                ['rid' => '0001A69C', 'plugin' => 'Skyrim.esm', 'name' => 'Ulfberth', 'role' => 'uncle', 'label' => 'Husband', 'family' => true, 'rank' => 4],
                ['rid' => 'FF000001', 'plugin' => 'Skyrim.esm', 'name' => 'Spawned', 'role' => 'child', 'label' => 'Son', 'family' => true, 'rank' => 0],
            ]], 0, '11111111-1111-1111-1111-111111111111', '22222222-2222-2222-2222-222222222222');
        self::assertCount(1, $request->relationships);
        self::assertSame(['Proventus Avenicci', 'parent', 'Father', true, 3], [$request->relationships[0]['name'], $request->relationships[0]['role'],
            $request->relationships[0]['label'], $request->relationships[0]['family'], $request->relationships[0]['rank']]);
    }

    /** Stores a written diary entry of an NPC. */
    private function diary(int $characterId, int $gamets, string $text): void
    {
        $event = ContextEventDAO::findLatestEventAtOrBefore(WorkerDatabase::PLAYTHROUGH, $gamets)['id'];
        $this->database->connection->executeStatement(
            'INSERT INTO core_npc_diary (source, playthrough_id, character_id, source_digest, operation_id, status, connector_id, '
            . 'source_event_ids, first_event_id, last_event_id, source_count, gamets, gametm, text, started_at, written_at) '
            . "VALUES ('requested', ?, ?, ?, gen_random_uuid(), 'written', (SELECT MIN(id) FROM core_llm_connector), CAST(? AS JSONB), ?, ?, 1, ?, 0, ?, "
            . 'CLOCK_TIMESTAMP(), CLOCK_TIMESTAMP())',
            [WorkerDatabase::PLAYTHROUGH, $characterId, hash('sha256', $text), json_encode([$event], JSON_THROW_ON_ERROR), $event, $event, $gamets, $text]
        );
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
