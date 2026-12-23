<?php

/**
 * Learns the sentiment relationships of NPCs toward the player in the background (trial, Phase 1).
 *
 * A unit is one NPC with relationships.sentiments.enabled that talked with the player (or already has a snapshot)
 * and has events or diary entries after its last snapshot. The unit reads its newest snapshot and the next events
 * and diaries in one short worker-control capture, evaluates them with the decision model outside any
 * transaction (SentimentEngine, at most MAX_EVALUATIONS per unit), and appends the new snapshot only while the
 * capture still holds: a save or load meanwhile drops the result, and the next run starts again from the newest
 * surviving snapshot, where the reply cache makes the repeated questions free. The old relationship worker is
 * not touched. Without a decision connector the worker stays idle.
 */
declare(strict_types=1);

namespace Chim\Workers\Sentiments;

use Chim\Core\DbManager\Dao\ContextEventDAO;
use Chim\Core\DbManager\Dao\RequestedDiaryDAO;
use Chim\Core\Entities\System\Npc;
use Chim\Core\Entities\System\NpcSentiment;
use Chim\Core\Entities\System\Playthrough;
use Chim\Core\Entities\System\WorkerUnit;
use Chim\Drivers\Llm\Drivers\DecisionModelDriver;
use Chim\Drivers\Llm\Exception\DriverConfigurationException;
use Chim\Drivers\Llm\Exception\ModelDeferred;
use Chim\Drivers\Llm\LLMWrapper;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\SentimentManager\SentimentEngine;
use Chim\Managers\SentimentManager\SentimentEvaluator;
use Chim\Managers\SentimentManager\SentimentManager;
use Chim\Managers\SentimentManager\SentimentSources;
use Chim\Workers\WorkerInterface;
use Chim\Workers\WorkerLimits;
use Chim\Workers\WorkerReport;
use Closure;
use Throwable;

final class SentimentWorker implements WorkerInterface
{
    public const NAME = 'sentiments';

    // Model evaluations of one NPC per run; the rest waits for the next run.
    public const MAX_EVALUATIONS = 20;
    private const EVENT_BATCH = 300;
    private const DIARY_BATCH = 40;
    // Newest dialogue lines scanned for the NPCs that talked with the player.
    private const CANDIDATE_SCAN = 3000;

    /**
     * Uses the stored decision connector by default; tests pass a driver factory, a configuration and a clock.
     *
     * @param (Closure(int): DecisionModelDriver)|null $driverFor
     * @param (Closure(): int)|null $clock Unix time, for the settle delay of a chain.
     */
    public function __construct(
        private readonly ?Closure $driverFor = null,
        private readonly ?ConfigManager $config = null,
        private readonly ?Closure $clock = null,
        private readonly bool $cache = true,
    ) {
    }

    public function name(): string
    {
        return self::NAME;
    }

    public function description(): string
    {
        return 'Learns the sentiment relationships of enabled NPCs toward the player from their dialogue, diaries, thoughts, fights and trades.';
    }

    /**
     * Counts the enabled NPCs with new events or diaries; nothing is claimed and no model is asked.
     */
    public function pendingUnits(): int
    {
        $playthroughId = Playthrough::findActiveId();

        return $playthroughId === null ? 0 : count($this->pending($playthroughId, $this->config ?? new ConfigManager()));
    }

    /**
     * Evaluates pending NPCs, one at a time, until none is left or a limit is reached.
     */
    public function run(WorkerLimits $limits): WorkerReport
    {
        $playthroughId = Playthrough::findActiveId();
        if ($playthroughId === null) {
            return WorkerReport::idle(self::NAME, 'no_active_playthrough');
        }
        $config = $this->config ?? new ConfigManager();
        $pending = $this->pending($playthroughId, $config);
        if ($pending === []) {
            return (new WorkerReport(self::NAME))->finish(0);
        }
        $connectorId = self::connectorId($config);
        if ($connectorId === null) {
            return WorkerReport::idle(self::NAME, 'no_decision_connector');
        }
        try {
            $driver = ($this->driverFor ?? static fn (int $id): DecisionModelDriver => LLMWrapper::forDecisionConnectorId($id))($connectorId);
        } catch (DriverConfigurationException) {
            return WorkerReport::failed(self::NAME, 'decision_connector_unusable');
        }
        $evaluator = new SentimentEvaluator($driver, $this->cache);
        $report = new WorkerReport(self::NAME);
        $waiting = array_map('intval', WorkerUnit::findWaitingKeys(self::NAME));
        $attempted = 0;
        foreach ($pending as $characterId) {
            if ($limits->reached($attempted) || $limits->stopRequested()) {
                break;
            }
            if (in_array($characterId, $waiting, true) || !WorkerUnit::tryLock(self::NAME, $characterId)) {
                $report->unitsSkipped++;
                continue;
            }
            try {
                $attempted++;
                if ($this->runUnit($playthroughId, $characterId, $evaluator)) {
                    $report->unitsDone++;
                } else {
                    $report->unitsSkipped++;
                }
                WorkerUnit::clear(self::NAME, (string) $characterId);
            } catch (ModelDeferred) {
                return $report->deferred();
            } catch (Throwable $exception) {
                // Only the class is kept: a provider or database message could repeat a line.
                WorkerUnit::recordFailure(self::NAME, (string) $characterId, $exception::class);
                $report->addFailure('npc #' . $characterId, $exception::class);
            } finally {
                WorkerUnit::unlock(self::NAME, $characterId);
            }
        }

        return $report->finish(max(0, count($this->pending($playthroughId, $config)) - count($waiting)));
    }

    /**
     * Returns the decision connector of the worker: its own setting, else the Decisions connector; never a chat one.
     */
    public static function connectorId(ConfigManager $config): ?int
    {
        return ConfigManager::usableDecisionConnectorId($config->decisionConnectorId(ConfigManager::RELATIONSHIP_SENTIMENTS_CONNECTOR_ID));
    }

    /**
     * Evaluates the next items of one NPC and appends its snapshot; false when nothing could be stored yet.
     */
    private function runUnit(string $playthroughId, int $characterId, SentimentEvaluator $evaluator): bool
    {
        $captured = Playthrough::captureWorkerControl(static function (array $control) use ($playthroughId, $characterId): ?array {
            if ($control['playthrough_id'] !== $playthroughId) {
                return null;
            }
            $snapshot = NpcSentiment::latestTowardPlayer($playthroughId, $characterId);
            $state = $snapshot['state'] ?? SentimentEngine::initialState();

            return ['state' => $state] + self::inputsAfter($playthroughId, $characterId, $state['cursor']);
        });
        $input = $captured['input'] ?? null;
        if (!is_array($input)) {
            return false;
        }
        $npcName = Npc::findByCharacterId($characterId)?->getCanonicalName() ?: "NPC #{$characterId}";
        $names = SentimentManager::playerNamesFor($playthroughId);
        $playerName = $names['display'];
        $sources = new SentimentSources($characterId, $npcName, $playerName, $names['match']);
        $items = $sources->items($input['events'], $input['diaries'], ($this->clock ?? time(...))());
        if ($items === []) {
            return false;
        }
        $engine = new SentimentEngine($evaluator);
        $state = $input['state'];
        foreach ($items as $item) {
            if ($engine->evaluations >= self::MAX_EVALUATIONS && in_array($item['kind'], ['chain', 'reflection', 'combat'], true)) {
                break;
            }
            $state = $engine->apply($state, $item, $npcName, $playerName);
        }
        $snapshot = self::snapshotOf($playthroughId, $characterId, $state);
        $published = Playthrough::withCurrentWorkerCapture($captured, static fn (): int => NpcSentiment::append($snapshot));

        return ($published['outcome'] ?? null) === 'accepted';
    }

    /**
     * Returns the snapshot row of a state toward the player, with the vector and labels at its cursor's time.
     *
     * @param array<string, mixed> $state
     * @return array<string, mixed>
     */
    public static function snapshotOf(string $playthroughId, int $characterId, array $state): array
    {
        $cursor = $state['cursor'];
        $last = [$cursor['event']['gamets'], $cursor['event']['gametm']] >= [$cursor['diary']['gamets'], $cursor['diary']['gametm']]
            ? $cursor['event'] : $cursor['diary'];

        return [
            'playthrough_id' => $playthroughId,
            'source_character_id' => $characterId,
            'target_character_id' => null,
            'cursor_gamets' => (int) $last['gamets'],
            'cursor_gametm' => (int) $last['gametm'],
            'cursor_event_id' => $cursor['event']['id'] > 0 ? (int) $cursor['event']['id'] : null,
            'cursor_diary_id' => $cursor['diary']['id'] > 0 ? (int) $cursor['diary']['id'] : null,
            'state' => $state,
            'vector' => SentimentEngine::vectorAt($state, (int) $last['gamets']),
            'labels' => SentimentEngine::labelsAt($state, (int) $last['gamets'], (int) $last['gametm']),
            'evaluations' => (int) $state['interactions'],
        ];
    }

    /**
     * Reads the events and diary entries of one NPC in one playthrough after a cursor; a full batch of one kind limits the other to its time,
     * so nothing is evaluated ahead of a row not read yet.
     *
     * @param array<string, array{id: int, gamets: int, gametm: int}> $cursor
     * @return array{events: list<array<string, mixed>>, diaries: list<array<string, mixed>>}
     */
    public static function inputsAfter(string $playthroughId, int $characterId, array $cursor): array
    {
        $event = $cursor['event'];
        $diary = $cursor['diary'];
        $events = ContextEventDAO::findSentimentSources($playthroughId, $characterId, (int) $event['gamets'], (int) $event['gametm'], (int) $event['id'], self::EVENT_BATCH);
        $diaries = RequestedDiaryDAO::findWrittenAfter($playthroughId, $characterId, (int) $diary['gamets'], (int) $diary['gametm'], (int) $diary['id'], self::DIARY_BATCH);
        $until = static fn (array $rows, array $limit): array => array_values(array_filter(
            $rows,
            static fn (array $row): bool => [$row['gamets'], $row['gametm']] <= [$limit['gamets'], $limit['gametm']]
        ));
        if (count($events) === self::EVENT_BATCH) {
            $diaries = $until($diaries, $events[array_key_last($events)]);
        }
        if (count($diaries) === self::DIARY_BATCH) {
            $events = $until($events, $diaries[array_key_last($diaries)]);
        }

        return ['events' => $events, 'diaries' => $diaries];
    }

    /**
     * Returns the enabled NPCs with something new to read, in the active playthrough, least recently advanced first.
     *
     * @return list<int>
     */
    private function pending(string $playthroughId, ConfigManager $config): array
    {
        $candidates = array_values(array_unique([
            ...ContextEventDAO::findPlayerConversationPartners($playthroughId, self::CANDIDATE_SCAN),
            ...NpcSentiment::sourcesTowardPlayer($playthroughId),
        ]));
        $pending = [];
        foreach ($candidates as $characterId) {
            if (!SentimentManager::enabledFor($config, $characterId)) {
                continue;
            }
            $latest = NpcSentiment::latestTowardPlayer($playthroughId, $characterId);
            $state = $latest['state'] ?? SentimentEngine::initialState();
            $event = $state['cursor']['event'];
            $diary = $state['cursor']['diary'];
            if (ContextEventDAO::findSentimentSources($playthroughId, $characterId, (int) $event['gamets'], (int) $event['gametm'], (int) $event['id'], 1) !== []
                || RequestedDiaryDAO::findWrittenAfter($playthroughId, $characterId, (int) $diary['gamets'], (int) $diary['gametm'], (int) $diary['id'], 1) !== []) {
                $pending[$characterId] = (int) ($latest['id'] ?? 0);
            }
        }
        // Least recently advanced first (an NPC without a snapshot before all), so a long backlog of one NPC does not
        // keep the others waiting while the supervisor runs one unit at a time.
        uksort($pending, static fn (int $a, int $b): int => [$pending[$a], $a] <=> [$pending[$b], $b]);

        return array_keys($pending);
    }
}
