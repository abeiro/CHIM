<?php

/**
 * Learns the sentiments of NPCs toward the player in the background (Phase 1) and, with sentiments.npc_learning on,
 * between NPCs (Phase 2).
 *
 * A unit is one NPC with sentiments.enabled that talked with the player (or already has a snapshot)
 * and has events or diary entries after its last snapshot. The unit reads its newest snapshot and the next events
 * and diaries in one short worker-control capture, evaluates them with the decision model outside any
 * transaction (SentimentEngine, at most sentiments.evaluations_per_pass model requests per unit), and
 * appends the new snapshot only while the capture still holds: a save or load meanwhile drops the result, and the
 * next run starts again from the newest surviving snapshot, where the reply cache makes the repeated questions free.
 * An NPC that was never evaluated starts where sentiments.backfill says (its whole history, the last
 * days, or now); a start other than the beginning is stored at once as a snapshot, so it does not move.
 *
 * Recalculations (core_npc_sentiment_recalculation) run first: each pass advances a job's own state the same way
 * and, once it has caught up, replaces the pair's snapshots with it and deletes the job. While a job waits, its
 * NPC is not evaluated the ordinary way. All model requests share sentiments.requests_per_hour
 * (counted in core_llm_request_log); when it is used up the worker stays idle. Without a decision connector the
 * worker stays idle.
 *
 * NPC -> NPC pairs run after the player's units, with the same engine and settings of the source NPC. A pair is a
 * source NPC that spoke to a target NPC in the newest CANDIDATE_SCAN lines, or a pair learned before (state.learned),
 * when either NPC has sentiments.enabled. It is pending when, after its cursor, the source spoke to the target, they
 * fought or traded, or the source wrote a diary entry or thought naming the target by a full name. A pair learned for
 * the first time starts sentiments.npc_backfill_days before the newest event, from its bio seed's feelings and evidence
 * when it has one. Its requests are logged as SentimentEvaluator::NPC_LOG_PURPOSE and share
 * sentiments.npc_requests_per_hour, which does not take from the player's budget.
 */
declare(strict_types=1);

namespace Chim\Workers\Sentiments;

use Chim\Core\DbManager\Dao\ContextEventDAO;
use Chim\Core\DbManager\Dao\LlmRequestLogDAO;
use Chim\Core\DbManager\Dao\NpcSentimentDAO;
use Chim\Core\DbManager\Dao\NpcSentimentRecalculationDAO;
use Chim\Core\DbManager\Dao\RequestedDiaryDAO;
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
use Chim\Managers\SentimentManager\SentimentParameters;
use Chim\Managers\SentimentManager\SentimentSeeds;
use Chim\Managers\WorldManager\WorldManager;
use Chim\Workers\WorkerInterface;
use Chim\Workers\WorkerLimits;
use Chim\Workers\WorkerReport;
use Closure;
use Throwable;

final class SentimentWorker implements WorkerInterface
{
    public const NAME = 'sentiments';
    // Lock and failure name of the NPC -> NPC pairs.
    public const NPC_UNIT = 'sentiments.npc';

    // Model requests of one NPC per run when the setting is unreadable; the rest waits for the next run.
    public const MAX_EVALUATIONS = 20;
    // Evaluations of one unit per run even when every answer is cached, so a pass stays short.
    private const MAX_CACHED_EVALUATIONS = 400;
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
        return 'Learns the sentiments of enabled NPCs toward the player, and between NPCs when that is on, from their dialogue, diaries, thoughts, fights and trades.';
    }

    /**
     * Counts the enabled NPCs with new events or diaries; nothing is claimed and no model is asked.
     */
    public function pendingUnits(): int
    {
        $playthroughId = Playthrough::findActiveId();

        if ($playthroughId === null) {
            return 0;
        }
        $config = $this->config ?? new ConfigManager();
        $jobs = self::enabledJobs($playthroughId, $config);

        $npcJobs = self::enabledNpcJobs($playthroughId, $config);

        return count($jobs) + count($this->pending($playthroughId, $config, $jobs)) + count($npcJobs) + count($this->pendingPairs($playthroughId, $config, $npcJobs));
    }

    /**
     * Pending NPC -> NPC recalculations of pairs that are still learned (see SentimentManager::pairEnabled()); the others
     * wait, spending nothing.
     *
     * @return list<array{0: int, 1: int}>
     */
    private static function enabledNpcJobs(string $playthroughId, ConfigManager $config): array
    {
        return array_values(array_filter(
            NpcSentimentRecalculationDAO::pendingTowardNpcs($playthroughId),
            static fn (array $pair): bool => SentimentManager::pairEnabled($config, $pair[0], $pair[1])
        ));
    }

    /**
     * Pending recalculations of NPCs that still have Sentiments on. A job of an NPC switched off waits,
     * spending nothing, and resumes when it is switched on again.
     *
     * @return list<int>
     */
    private static function enabledJobs(string $playthroughId, ConfigManager $config): array
    {
        return array_values(array_filter(
            NpcSentimentRecalculationDAO::pendingTowardPlayer($playthroughId),
            static fn (int $characterId): bool => SentimentManager::enabledFor($config, $characterId)
        ));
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
        $jobs = self::enabledJobs($playthroughId, $config);
        $pending = $this->pending($playthroughId, $config, $jobs);
        $npcJobs = self::enabledNpcJobs($playthroughId, $config);
        $pairs = [...array_map(static fn (array $pair): array => [...$pair, true], $npcJobs),
            ...array_map(static fn (array $pair): array => [...$pair, false], $this->pendingPairs($playthroughId, $config, $npcJobs))];
        if ($pending === [] && $jobs === [] && $pairs === []) {
            return (new WorkerReport(self::NAME))->finish(0);
        }
        $budget = self::remainingBudget($config);
        $npcBudget = self::remainingNpcBudget($config);
        if (($budget === 0 || ($pending === [] && $jobs === [])) && ($npcBudget === 0 || $pairs === [])) {
            return WorkerReport::idle(self::NAME, 'hourly_request_budget_used');
        }
        $perPass = self::evaluationsPerPass($config);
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
        $units = $budget === 0 ? []
            : [...array_map(static fn (int $id): array => [$id, true], $jobs), ...array_map(static fn (int $id): array => [$id, false], $pending)];
        foreach ($units as [$characterId, $isJob]) {
            if ($limits->reached($attempted) || $limits->stopRequested()) {
                break;
            }
            // Read again for each NPC: the request log counts every process's requests (this run's included) as they
            // start, so a report from the editor or another run spends from the same hourly budget.
            $remaining = $budget === null ? null : self::remainingBudget($config);
            $limit = $remaining === null ? $perPass : min($perPass, $remaining);
            if ($limit <= 0) {
                break;
            }
            if (in_array($characterId, $waiting, true) || !WorkerUnit::tryLock(self::NAME, $characterId)) {
                $report->unitsSkipped++;
                continue;
            }
            try {
                $attempted++;
                $done = $isJob
                    ? $this->runJob($playthroughId, $characterId, $evaluator, $config, $limit)
                    : $this->runUnit($playthroughId, $characterId, $evaluator, $config, $limit);
                if ($done) {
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

        if ($npcBudget !== 0 && $pairs !== []) {
            $npcEvaluator = new SentimentEvaluator($driver, $this->cache, true, false, SentimentEvaluator::NPC_LOG_PURPOSE);
            $waitingPairs = WorkerUnit::findWaitingKeys(self::NPC_UNIT);
            foreach ($pairs as [$sourceId, $targetId, $isJob]) {
                if ($limits->reached($attempted) || $limits->stopRequested()) {
                    break;
                }
                $remaining = $npcBudget === null ? null : self::remainingNpcBudget($config);
                $limit = $remaining === null ? $perPass : min($perPass, $remaining);
                if ($limit <= 0) {
                    break;
                }
                $key = "{$sourceId}:{$targetId}";
                $lock = self::NPC_UNIT . ':' . $sourceId;
                if (in_array($key, $waitingPairs, true) || !WorkerUnit::tryLock($lock, $targetId)) {
                    $report->unitsSkipped++;
                    continue;
                }
                try {
                    $attempted++;
                    $done = $isJob
                        ? $this->runJob($playthroughId, $sourceId, $npcEvaluator, $config, $limit, $targetId)
                        : $this->runPair($playthroughId, $sourceId, $targetId, $npcEvaluator, $config, $limit);
                    if ($done) {
                        $report->unitsDone++;
                    } else {
                        $report->unitsSkipped++;
                    }
                    WorkerUnit::clear(self::NPC_UNIT, $key);
                } catch (ModelDeferred) {
                    return $report->deferred();
                } catch (Throwable $exception) {
                    WorkerUnit::recordFailure(self::NPC_UNIT, $key, $exception::class);
                    $report->addFailure("npc #{$sourceId} -> npc #{$targetId}", $exception::class);
                } finally {
                    WorkerUnit::unlock($lock, $targetId);
                }
            }
        }

        $jobs = NpcSentimentRecalculationDAO::pendingTowardPlayer($playthroughId);
        $npcJobs = self::enabledNpcJobs($playthroughId, $config);
        $left = count($jobs) + count($this->pending($playthroughId, $config, $jobs)) - count($waiting)
            + count($npcJobs) + count($this->pendingPairs($playthroughId, $config, $npcJobs));

        return $report->finish(max(0, $left));
    }

    /**
     * Returns the model requests still allowed this hour, or null without a limit.
     */
    public static function remainingBudget(ConfigManager $config): ?int
    {
        $perHour = $config->get(ConfigManager::SENTIMENTS_REQUESTS_PER_HOUR);
        if (!is_int($perHour) || $perHour <= 0) {
            return null;
        }

        return max(0, $perHour - LlmRequestLogDAO::countRecent(SentimentEvaluator::LOG_PURPOSE, 3600));
    }

    /**
     * Returns the model requests about feelings between NPCs still allowed this hour, or null without a limit.
     */
    public static function remainingNpcBudget(ConfigManager $config): ?int
    {
        $perHour = $config->get(ConfigManager::SENTIMENTS_NPC_REQUESTS_PER_HOUR);
        if (!is_int($perHour) || $perHour <= 0) {
            return null;
        }

        return max(0, $perHour - LlmRequestLogDAO::countRecent(SentimentEvaluator::NPC_LOG_PURPOSE, 3600));
    }

    /**
     * Returns where an NPC -> NPC pair learned for the first time starts reading: the newest event at or before
     * sentiments.npc_backfill_days before the newest event (the newest event itself with 0), or null when the save has
     * no event that old (then it reads its whole, shorter, history).
     *
     * @return array{id: int, gamets: int, gametm: int}|null
     */
    public static function npcBackfillStart(ConfigManager $config, string $playthroughId): ?array
    {
        $latest = ContextEventDAO::findLatestGamets($playthroughId);
        if ($latest === null) {
            return null;
        }
        $days = $config->get(ConfigManager::SENTIMENTS_NPC_BACKFILL_DAYS);
        $days = is_int($days) || is_float($days) ? max(0.0, (float) $days) : 1.0;

        return ContextEventDAO::findLatestEventAtOrBefore($playthroughId, $days <= 0.0 ? null : $latest - (int) round($days * WorldManager::GAMETS_PER_DAY));
    }

    /**
     * Returns the state an NPC -> NPC pair learns from: its newest learned snapshot's, else a new one at the backfill
     * start that keeps the feelings, evidence and seed of a seeded row (its anchor moved to the start, so the seed does
     * not fade for the time before learning began).
     *
     * @param array<string, mixed>|null $latest The pair's newest snapshot.
     * @param array{id: int, gamets: int, gametm: int}|null $start
     * @return array<string, mixed>
     */
    public static function pairState(?array $latest, ?array $start): array
    {
        if ($latest !== null && ($latest['state']['learned'] ?? false) === true) {
            return $latest['state'];
        }
        $state = SentimentEngine::initialState($start);
        $seed = $latest['state'] ?? null;
        if (is_array($seed) && is_array($seed['anchor'] ?? null)) {
            $origin = [
                'anchor' => ['vector' => array_map('intval', $seed['anchor']['vector']), 'gamets' => (int) $seed['anchor']['gamets']],
                'evidence' => is_array($seed['evidence'] ?? null) ? array_values($seed['evidence']) : [],
                'interactions' => (int) ($seed['interactions'] ?? 0),
            ] + (is_array($seed['seed'] ?? null) ? ['seed' => $seed['seed']] : []);
            $state['anchor'] = ['vector' => $origin['anchor']['vector'], 'gamets' => max($origin['anchor']['gamets'], (int) $state['cursor']['event']['gamets'])];
            $state['evidence'] = $origin['evidence'];
            $state['interactions'] = $origin['interactions'];
            if (isset($origin['seed'])) {
                $state['seed'] = $origin['seed'];
            }
            // What the pair started from, so a recalculation starts from it again after the seed row is gone.
            $state['origin'] = $origin;
        }
        $state['learned'] = true;

        return $state;
    }

    /**
     * The fresh state a recalculation of an NPC -> NPC pair starts from: where its learned history starts, from what it
     * started with (state.origin), else what the pair would start from now (see pairState()).
     *
     * @return array<string, mixed>
     */
    public static function pairStartState(ConfigManager $config, string $playthroughId, int $sourceId, int $targetId): array
    {
        // A pair with no row yet starts from its bio seed all the same (the seed row is written only on npc.add).
        $latest = NpcSentimentDAO::latest($playthroughId, $sourceId, $targetId) ?? SentimentSeeds::startOf($playthroughId, $sourceId, $targetId);
        if (($latest['state']['learned'] ?? false) !== true) {
            return self::pairState($latest, self::npcBackfillStart($config, $playthroughId));
        }
        $state = $latest['state'];

        return self::pairState(self::originOf($state, $playthroughId, $sourceId, $targetId), is_array($state['start'] ?? null) ? $state['start'] : null);
    }

    /**
     * What a learned pair started from, as a snapshot for pairState(): its state.origin, else its bio seed now (a pair
     * that began learning without a seed row has no origin, yet its recalculation starts from the seed); null for none.
     *
     * @param array<string, mixed> $state
     * @return array<string, mixed>|null
     */
    private static function originOf(array $state, string $playthroughId, int $sourceId, int $targetId): ?array
    {
        return is_array($state['origin'] ?? null) ? ['state' => $state['origin']] : SentimentSeeds::startOf($playthroughId, $sourceId, $targetId);
    }

    /**
     * Returns the model requests one NPC may use in one run.
     */
    public static function evaluationsPerPass(ConfigManager $config): int
    {
        $value = $config->get(ConfigManager::SENTIMENTS_EVALUATIONS_PER_PASS);

        return is_int($value) && $value > 0 ? $value : self::MAX_EVALUATIONS;
    }

    /**
     * Applies items to a state until they run out or the unit has used its model requests.
     *
     * @param list<array<string, mixed>> $items
     * @param array<string, mixed> $state
     * @param bool|null $complete Set to whether every item was applied.
     * @return array<string, mixed>
     */
    public static function evaluate(SentimentEngine $engine, SentimentEvaluator $evaluator, array $state, array $items, string $npcName, string $playerName, int $limit, ?bool &$complete = null): array
    {
        $before = $evaluator->requests;
        $complete = true;
        foreach ($items as $item) {
            $costly = in_array($item['kind'], ['chain', 'reflection', 'combat'], true);
            if ($costly && ($evaluator->requests - $before >= $limit || $engine->evaluations >= self::MAX_CACHED_EVALUATIONS)) {
                $complete = false;
                break;
            }
            $state = $engine->apply($state, $item, $npcName, $playerName);
        }

        return $state;
    }

    /**
     * Returns the decision connector of the worker: its own setting, else the Decisions connector; never a chat one.
     */
    public static function connectorId(ConfigManager $config): ?int
    {
        return ConfigManager::usableDecisionConnectorId($config->decisionConnectorId(ConfigManager::SENTIMENTS_CONNECTOR_ID));
    }

    /**
     * Evaluates the next items of one NPC and appends its snapshot; false when nothing could be stored yet.
     */
    private function runUnit(string $playthroughId, int $characterId, SentimentEvaluator $evaluator, ConfigManager $config, int $limit): bool
    {
        $captured = Playthrough::captureWorkerControl(static function (array $control) use ($playthroughId, $characterId, $config): ?array {
            if ($control['playthrough_id'] !== $playthroughId) {
                return null;
            }
            $snapshot = NpcSentiment::latestTowardPlayer($playthroughId, $characterId);
            $fresh = $snapshot === null;
            $state = $snapshot['state'] ?? SentimentEngine::initialState(SentimentManager::backfillStart($config, $playthroughId));

            return ['state' => $state, 'fresh' => $fresh] + self::inputsAfter($playthroughId, $characterId, $state['cursor']);
        });
        $input = $captured['input'] ?? null;
        if (!is_array($input)) {
            return false;
        }
        $parameters = SentimentParameters::forCharacter($config, $characterId);
        $state = $input['state'];
        $items = $this->itemsOf($playthroughId, $characterId, $input, $names);
        // A backfill start is stored even with nothing to read yet, so "from now on" stays where it was set.
        if ($items === [] && !($input['fresh'] && is_array($state['start'] ?? null))) {
            return false;
        }
        $state = self::evaluate(new SentimentEngine($evaluator, $parameters), $evaluator, $state, $items, $names['npc'], $names['player'], $limit);
        $snapshot = self::snapshotOf($playthroughId, $characterId, $state, $parameters);
        $published = Playthrough::withCurrentWorkerCapture($captured, static fn (): int => NpcSentiment::append($snapshot));

        return ($published['outcome'] ?? null) === 'accepted';
    }

    /**
     * Advances the recalculation of one NPC; when it has caught up, replaces the NPC's snapshots and ends the job.
     */
    private function runJob(string $playthroughId, int $characterId, SentimentEvaluator $evaluator, ConfigManager $config, int $limit, ?int $targetId = null): bool
    {
        $captured = Playthrough::captureWorkerControl(static function (array $control) use ($playthroughId, $characterId, $targetId): ?array {
            if ($control['playthrough_id'] !== $playthroughId) {
                return null;
            }
            $job = NpcSentimentRecalculationDAO::find($playthroughId, $characterId, $targetId);
            if ($job === null) {
                return null;
            }
            $state = $job['state'];
            $cursor = $state['cursor'] ?? null;
            // A load removed the rows the job had read up to: start it over from where its history begins.
            $lost = !is_array($cursor)
                || ((int) ($cursor['event']['id'] ?? 0) > 0 && $job['cursor_event_id'] === null)
                || ((int) ($cursor['diary']['id'] ?? 0) > 0 && $job['cursor_diary_id'] === null);
            if ($lost) {
                $start = is_array($state['start'] ?? null) ? ContextEventDAO::findLatestEventAtOrBefore($playthroughId, (int) $state['start']['gamets']) : null;
                $state = $targetId === null ? SentimentEngine::initialState($start)
                    : self::pairState(self::originOf($state, $playthroughId, $characterId, $targetId), $start);
            }

            return ['job' => $job['id'], 'state' => $state] + self::inputsAfter($playthroughId, $characterId, $state['cursor']);
        });
        $input = $captured['input'] ?? null;
        if (!is_array($input)) {
            return false;
        }
        $parameters = SentimentParameters::forCharacter($config, $characterId, $targetId);
        $state = $input['state'];
        $items = $this->itemsOf($playthroughId, $characterId, $input, $names, $targetId);
        $requests = $evaluator->requests;
        $engine = new SentimentEngine($evaluator, $parameters, $targetId !== null,
            $targetId === null ? null : SentimentManager::inverseKinship($playthroughId, $characterId, $targetId));
        $state = self::evaluate($engine, $evaluator, $state, $items, $names['npc'], $names['player'], $limit, $complete);
        // Caught up: nothing was left to read, or every item was applied and neither batch was full.
        $caughtUp = $items === [] || ($complete && count($input['events']) < self::EVENT_BATCH && count($input['diaries']) < self::DIARY_BATCH);
        $jobId = (int) $input['job'];
        $cursor = $state['cursor'];
        $eventId = $cursor['event']['id'] > 0 ? (int) $cursor['event']['id'] : null;
        $diaryId = $cursor['diary']['id'] > 0 ? (int) $cursor['diary']['id'] : null;
        if ($caughtUp) {
            $snapshot = $eventId === null && $diaryId === null ? null : self::snapshotOf($playthroughId, $characterId, $state, $parameters, $targetId);
            $published = Playthrough::withCurrentWorkerCapture($captured, static fn (): bool => NpcSentimentRecalculationDAO::finish($jobId, $snapshot));
        } else {
            $spent = $evaluator->requests - $requests;
            $published = Playthrough::withCurrentWorkerCapture($captured, static fn (): bool => NpcSentimentRecalculationDAO::advance($jobId, $state, $eventId, $diaryId, $engine->evaluations, $spent));
        }

        return ($published['outcome'] ?? null) === 'accepted';
    }

    /**
     * Evaluates the next items of one NPC -> NPC pair and appends its snapshot; false when nothing could be stored yet.
     */
    private function runPair(string $playthroughId, int $sourceId, int $targetId, SentimentEvaluator $evaluator, ConfigManager $config, int $limit): bool
    {
        $captured = Playthrough::captureWorkerControl(static function (array $control) use ($playthroughId, $sourceId, $targetId, $config): ?array {
            if ($control['playthrough_id'] !== $playthroughId) {
                return null;
            }
            $latest = NpcSentimentDAO::latest($playthroughId, $sourceId, $targetId) ?? SentimentSeeds::startOf($playthroughId, $sourceId, $targetId);
            $fresh = ($latest['state']['learned'] ?? false) !== true;
            $state = self::pairState($latest, $fresh ? self::npcBackfillStart($config, $playthroughId) : null);

            return ['state' => $state, 'fresh' => $fresh] + self::inputsAfter($playthroughId, $sourceId, $state['cursor']);
        });
        $input = $captured['input'] ?? null;
        if (!is_array($input)) {
            return false;
        }
        $parameters = SentimentParameters::forCharacter($config, $sourceId, $targetId);
        $state = $input['state'];
        $items = $this->itemsOf($playthroughId, $sourceId, $input, $names, $targetId);
        [$npcName, $targetName] = [$names['npc'], $names['player']];
        if ($items === [] && !$input['fresh']) {
            return false;
        }
        $engine = new SentimentEngine($evaluator, $parameters, true, SentimentManager::inverseKinship($playthroughId, $sourceId, $targetId));
        $state = self::evaluate($engine, $evaluator, $state, $items, $npcName, $targetName, $limit);
        $cursor = $state['cursor'];
        if ($cursor['event']['id'] <= 0 && $cursor['diary']['id'] <= 0) {
            return false;
        }
        $snapshot = self::snapshotOf($playthroughId, $sourceId, $state, $parameters, $targetId);
        $published = Playthrough::withCurrentWorkerCapture($captured, static fn (): int => NpcSentiment::append($snapshot));

        return ($published['outcome'] ?? null) === 'accepted';
    }

    /**
     * Returns the NPC -> NPC pairs with something new to learn, least recently advanced first; none while
     * sentiments.npc_learning is off.
     *
     * @param list<array{0: int, 1: int}> $skip Pairs with a pending recalculation.
     * @return list<array{0: int, 1: int}>
     */
    private function pendingPairs(string $playthroughId, ConfigManager $config, array $skip = []): array
    {
        $pairs = [];
        foreach ([...ContextEventDAO::findNpcConversationPairs($playthroughId, self::CANDIDATE_SCAN), ...NpcSentimentDAO::learnedNpcPairs($playthroughId)] as [$sourceId, $targetId]) {
            $pairs["{$sourceId}:{$targetId}"] = [$sourceId, $targetId];
        }
        foreach ($skip as [$sourceId, $targetId]) {
            unset($pairs["{$sourceId}:{$targetId}"]);
        }
        $enabled = [];
        $names = [];
        $start = null;
        $pending = [];
        foreach ($pairs as $key => [$sourceId, $targetId]) {
            $enabled[$sourceId] ??= SentimentManager::npcLearningFor($config, $sourceId);
            $enabled[$targetId] ??= SentimentManager::npcLearningFor($config, $targetId);
            if (!$enabled[$sourceId] && !$enabled[$targetId]) {
                continue;
            }
            $latest = NpcSentimentDAO::latest($playthroughId, $sourceId, $targetId);
            $learned = ($latest['state']['learned'] ?? false) === true;
            if (!$learned) {
                $start ??= ['start' => self::npcBackfillStart($config, $playthroughId)];
            }
            $cursor = self::pairState($latest, $learned ? null : $start['start'])['cursor'];
            $names[$targetId] ??= NpcSentimentDAO::findMatchNames($targetId);
            $event = $cursor['event'];
            $diary = $cursor['diary'];
            if (ContextEventDAO::hasNpcPairSourceAfter($playthroughId, $sourceId, $targetId, $names[$targetId], (int) $event['gamets'], (int) $event['gametm'], (int) $event['id'])
                || RequestedDiaryDAO::hasWrittenAfterNaming($playthroughId, $sourceId, $names[$targetId], (int) $diary['gamets'], (int) $diary['gametm'], (int) $diary['id'])) {
                $pending[$key] = $learned ? (int) $latest['id'] : 0;
            }
        }
        uksort($pending, static fn (string $a, string $b): int => [$pending[$a], $a] <=> [$pending[$b], $b]);

        return array_map(static fn (string $key): array => $pairs[$key], array_keys($pending));
    }

    /**
     * Turns the captured events and diaries of one NPC into engine items, and returns the names used.
     *
     * @param array<string, mixed> $input
     * @param array{npc: string, player: string}|null $names Set to the NPC's and the target's (the player's) display names.
     * @return list<array<string, mixed>>
     */
    private function itemsOf(string $playthroughId, int $characterId, array $input, ?array &$names, ?int $targetId = null): array
    {
        $sources = SentimentManager::sourcesFor($playthroughId, $characterId, $targetId);
        $names = ['npc' => $sources->npcName(), 'player' => $sources->targetName()];

        return $sources->items($input['events'], $input['diaries'], ($this->clock ?? time(...))());
    }

    /**
     * Returns the snapshot row of a state toward the player (or toward another NPC), with the vector and labels at its
     * cursor's time.
     *
     * @param array<string, mixed> $state
     * @return array<string, mixed>
     */
    public static function snapshotOf(string $playthroughId, int $characterId, array $state, ?SentimentParameters $parameters = null, ?int $targetId = null): array
    {
        $cursor = $state['cursor'];
        $last = [$cursor['event']['gamets'], $cursor['event']['gametm']] >= [$cursor['diary']['gamets'], $cursor['diary']['gametm']]
            ? $cursor['event'] : $cursor['diary'];
        $inverse = $targetId === null ? null : SentimentManager::inverseKinship($playthroughId, $characterId, $targetId);

        return [
            'playthrough_id' => $playthroughId,
            'source_character_id' => $characterId,
            'target_character_id' => $targetId,
            'cursor_gamets' => (int) $last['gamets'],
            'cursor_gametm' => (int) $last['gametm'],
            'cursor_event_id' => $cursor['event']['id'] > 0 ? (int) $cursor['event']['id'] : null,
            'cursor_diary_id' => $cursor['diary']['id'] > 0 ? (int) $cursor['diary']['id'] : null,
            'state' => $state,
            'vector' => SentimentEngine::vectorAt($state, (int) $last['gamets'], $parameters, $inverse),
            'labels' => SentimentEngine::labelsAt($state, (int) $last['gamets'], (int) $last['gametm'], $parameters, $inverse),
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
    /**
     * @param list<int> $skip NPCs with a pending recalculation.
     */
    private function pending(string $playthroughId, ConfigManager $config, array $skip = []): array
    {
        $candidates = array_values(array_unique([
            ...ContextEventDAO::findPlayerConversationPartners($playthroughId, self::CANDIDATE_SCAN),
            ...NpcSentiment::sourcesTowardPlayer($playthroughId),
        ]));
        $pending = [];
        foreach ($candidates as $characterId) {
            if (in_array($characterId, $skip, true) || !SentimentManager::enabledFor($config, $characterId)) {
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
