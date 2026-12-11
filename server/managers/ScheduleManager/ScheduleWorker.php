<?php

/** Runs one explicit tick of one NPC's recurring schedule. No automatic runner calls it. */
declare(strict_types=1);

namespace Chevo\Managers\ScheduleManager;

use Chevo\Core\DbManager\Dao\NpcScheduleDAO;
use Chevo\Core\DbManager\Dao\NpcScheduleOccurrenceDAO;
use Chevo\Core\Entities\System\Playthrough;
use Chevo\Managers\GameRpc\GameCallFailedException;
use Chevo\Managers\GameRpc\GameRpcException;
use Chevo\Managers\GameRpc\ScheduleBroker;
use Chevo\Managers\WorldManager\WorldManager;
use Doctrine\DBAL\Connection;

final class ScheduleWorker
{
    private const TIMEOUT_MS = 2000;
    private const FIRST_STAY_SAMPLE_GAMETS = 2000;
    public const LOCK_NAMESPACE = 20261128;
    public const LOCK_SCHEDULE = 707;

    /** Reuses the same store for authored definitions and their occurrence and execution state. */
    public function __construct(
        private readonly Connection $connection,
        private readonly ScheduleBroker $broker,
    ) {}

    /**
     * Advances one pending operation, or claims the specified due schedule when the slot is idle.
     * Only workers share the advisory lock. No database transaction is kept open during a call.
     */
    public function tick(int $characterId, int $scheduleId, int $revision): string
    {
        $lock = [self::LOCK_NAMESPACE, self::LOCK_SCHEDULE];
        if (!$this->connection->convertToPHPValue(
            $this->connection->fetchOne('SELECT pg_try_advisory_lock(?, ?)', $lock),
            'boolean'
        )) {
            return 'busy';
        }
        try {
            $session = Playthrough::findActiveSession();
            if ($session === null) {
                return 'no_active_load';
            }
            $scope = $this->broker->clock($session['playthrough_id'], $session['session_id'], self::TIMEOUT_MS);
            $stored = $this->connection->fetchAssociative(
                'SELECT session_id, execution FROM core_npc_schedule_execution WHERE playthrough_id = ?',
                [$scope['playthrough_id']]
            );
            if ($stored !== false && $stored['session_id'] === $scope['session_id']) {
                return $this->advance($scope, json_decode($stored['execution'], true, 512, JSON_THROW_ON_ERROR));
            }
            if ($stored !== false) {
                $this->forget($scope['playthrough_id']);
            }
            if ($this->connection->fetchOne(
                'SELECT 1 FROM core_npc_task_destination_run WHERE playthrough_id = ? AND session_id = ?',
                [$scope['playthrough_id'], $scope['session_id']]
            ) !== false) {
                return 'destination_task_pending';
            }
            return $this->start($scope, $characterId, $scheduleId, $revision);
        } catch (GameCallFailedException $error) {
            if (in_array($error->errorCode, ['schedule_unavailable', 'release_failed'], true)) {
                // The native slot is unavailable or blocked until the next load. It cannot accept an apply.
                $this->forget($session['playthrough_id']);
                return $error->errorCode;
            }
            return 'game_unconfirmed';
        } catch (GameRpcException) {
            // An exception can follow a successful native mutation. The saved phase is reconciled on the next tick.
            return 'game_unconfirmed';
        } finally {
            $this->connection->fetchOne('SELECT pg_advisory_unlock(?, ?)', $lock);
        }
    }

    /** Resolves the NPC's single placed actor and snapshots its authored marker candidates. */
    private function start(array $scope, int $characterId, int $scheduleId, int $revision): string
    {
        $schedules = new NpcScheduleDAO($this->connection);
        $markers = $schedules->markerCandidates($scope['playthrough_id'], $characterId, $scheduleId, $revision);
        if ($markers === []) {
            return 'no_marker_candidate';
        }
        $actors = $this->connection->fetchAllAssociative(
            "SELECT plugin, refid FROM core_npc_actor WHERE character_id = ? AND plugin <> '' "
            . "AND refid ~ '^00[0-9A-Fa-f]{6}$' ORDER BY plugin, refid LIMIT 2",
            [$characterId]
        );
        if (count($actors) !== 1) {
            return 'ambiguous_actor';
        }
        $occurrences = new NpcScheduleOccurrenceDAO($this->connection);
        $claim = $occurrences->claim($scope['playthrough_id'], $characterId, $scheduleId, $revision,
            $scope['gamets'], WorldManager::startOffset(), $scope['session_id']);
        if ($claim['outcome'] !== NpcScheduleOccurrenceDAO::ACCEPTED) {
            return $claim['reason'];
        }
        $occurrence = $claim['occurrence'];
        if ($occurrence['state'] === NpcScheduleOccurrenceDAO::STATE_DISPATCHED) {
            return 'dispatch_without_execution';
        }
        $execution = [
            'phase' => 'travel_pending',
            'occurrence' => $occurrence,
            'actor' => $actors[0],
            'markers' => $markers,
            'candidate' => 0,
        ];
        $this->save($scope, $execution);
        return $this->advance($scope, $execution);
    }

    /**
     * Rechecks the exact authored revision and reconciles the saved operation before sending any new apply.
     * Every phase-changing call uses a persisted token so a restarted worker can check the same request.
     */
    private function advance(array $scope, array $run): string
    {
        $o = $run['occurrence'];
        $phase = $run['phase'];
        $travel = str_starts_with($phase, 'travel');
        $args = [$scope['playthrough_id'], $scope['session_id'], $scope['witness'], $o['token'] . ($travel ? ':travel' : ':stay')];
        $controlArgs = [...$args, self::TIMEOUT_MS];
        $dao = new NpcScheduleDAO($this->connection);
        $use = $dao->checkUse($scope['playthrough_id'], $o['character_id'], $o['schedule_id'], $o['revision']);
        $actorStillLinked = $this->connection->fetchOne(
            'SELECT 1 FROM core_npc_actor WHERE character_id = ? AND plugin = ? AND refid = ?',
            [$o['character_id'], $run['actor']['plugin'], $run['actor']['refid']]
        ) !== false;
        if (!$use['usable'] || !$actorStillLinked) {
            $this->broker->release(...$controlArgs);
            $this->forget($scope['playthrough_id']);
            return $use['reason'] ?? 'actor_changed';
        }
        if ($phase === 'travel_release') {
            $this->broker->release(...$controlArgs);
            if ($o['kind'] === 'visit') {
                return $this->finish($scope, $run, false);
            }
            $run['phase'] = 'stay_pending';
            $this->save($scope, $run);
            $next = $this->broker->clock($scope['playthrough_id'], $scope['session_id'], self::TIMEOUT_MS);
            return $this->advance($next, $run);
        }

        $marker = $run['markers'][$run['candidate']];
        $marker = ['plugin' => $marker['plugin'], 'refid' => $marker['refid']];
        try {
            $status = $this->broker->status(...$controlArgs);
        } catch (GameCallFailedException $error) {
            if ($error->errorCode === 'slot_changed') {
                $this->broker->release(...$controlArgs);
                $this->forget($scope['playthrough_id']);
                return 'native_slot_changed';
            }
            if ($error->errorCode !== 'not_held') {
                throw $error;
            }
            $status = null;
        }

        if (!$travel && ($status['state'] ?? null) === 'stayed' && ($status['stay_complete'] ?? null) === true) {
            return $scope['gamets'] >= $o['ends_at'] ? $this->finish($scope, $run, true) : 'stay_terminal_pending_clock';
        }
        if ($scope['gamets'] >= $o['ends_at']) {
            $released = $this->broker->release(...$controlArgs);
            if (!$travel && ($released['state'] ?? null) === 'stayed' && ($released['stay_complete'] ?? null) === true) {
                return $this->finish($scope, $run, true);
            }
            $this->forget($scope['playthrough_id']);
            return 'window_ended';
        }
        if ($status !== null && isset($status['disposition'])) {
            $this->forget($scope['playthrough_id']);
            return 'native_ended';
        }

        if ($phase === 'travel_no_marker') {
            return 'no_eligible_marker';
        }
        if ($status === null) {
            if ($phase !== 'travel_pending' && $phase !== 'stay_pending') {
                $this->forget($scope['playthrough_id']);
                return 'operation_lost';
            }
            if (!$travel && ($scope['gamets'] < $o['arrives_at']
                || $scope['gamets'] - $o['arrives_at'] > self::FIRST_STAY_SAMPLE_GAMETS)) {
                $this->forget($scope['playthrough_id']);
                return 'stay_start_missed';
            }
            $current = $dao->markerCandidates($scope['playthrough_id'], $o['character_id'], $o['schedule_id'], $o['revision']);
            if (!in_array($marker, $current, true)) {
                $this->forget($scope['playthrough_id']);
                return 'marker_changed';
            }
            try {
                $status = $this->broker->apply(...[
                    ...$args, $run['actor'], $marker, $travel ? 'travel' : 'stay',
                    $travel ? null : $o['ends_at'], $scope['gamets'], self::TIMEOUT_MS,
                ]);
            } catch (GameCallFailedException $error) {
                if ($travel && in_array($error->errorCode, ['target_not_found', 'target_unavailable'], true)) {
                    if (isset($run['markers'][$run['candidate'] + 1])) {
                        ++$run['candidate'];
                        $this->save($scope, $run);
                        return 'try_next_marker';
                    }
                    $run['phase'] = 'travel_no_marker';
                    $this->save($scope, $run);
                    return 'no_eligible_marker';
                }
                throw $error;
            }
            if (($status['token_retired'] ?? false) === true) {
                // An uncertain apply may have finished before the worker could read its reply.
                if (!$travel && ($status['state'] ?? null) === 'stayed' && ($status['stay_complete'] ?? null) === true) {
                    return $scope['gamets'] >= $o['ends_at'] ? $this->finish($scope, $run, true) : 'stay_terminal_pending_clock';
                }
                $this->forget($scope['playthrough_id']);
                return 'native_ended';
            }
        }

        try {
            $this->checkReceipt($status, $run, $marker, $travel);
        } catch (GameRpcException) {
            $this->broker->release(...$controlArgs);
            $this->forget($scope['playthrough_id']);
            return 'native_receipt_mismatch';
        }
        if ($phase === 'travel_pending') {
            $occurrences = new NpcScheduleOccurrenceDAO($this->connection);
            $dispatch = $occurrences->recordNativeDispatch($scope['playthrough_id'], $o['character_id'], $o['token'],
                $scope['session_id'], $o['revision'], $scope['gamets']);
            if ($dispatch['outcome'] !== NpcScheduleOccurrenceDAO::ACCEPTED) {
                $this->broker->release(...$controlArgs);
                $this->forget($scope['playthrough_id']);
                return $dispatch['reason'];
            }
        }
        $run['actor_rid'] = $status['actor_rid'];
        $run['target_rid'] = $status['target_rid'];
        $run['phase'] = $travel ? 'travel_active' : 'stay_active';
        if ($travel && ($status['state'] ?? null) === 'arrived' && ($status['actor_loaded'] ?? null) === true
            && ($status['within_radius'] ?? null) === true && ($status['package_observed'] ?? null) === true
            && ($o['kind'] === 'visit' || $scope['gamets'] >= $o['arrives_at'])) {
            $run['observed_arrival'] = $scope['gamets'];
            $run['phase'] = 'travel_release';
        }
        $this->save($scope, $run);
        return $run['phase'] === 'travel_release' ? $this->advance($scope, $run) : $run['phase'];
    }

    /** Rejects a reply about any other actor, marker, mode or Stay deadline. */
    private function checkReceipt(array $status, array $run, array $marker, bool $travel): void
    {
        $actorRid = $status['actor_rid'] ?? null;
        $targetRid = $status['target_rid'] ?? null;
        if (!self::matchesLocalId($actorRid, $run['actor']['refid'])
            || !self::matchesLocalId($targetRid, $marker['refid'])
            || $actorRid !== ($run['actor_rid'] ?? $actorRid)
            || $targetRid !== ($run['target_rid'] ?? $targetRid)
            || ($status['mode'] ?? null) !== ($travel ? 'travel' : 'stay')
            || ($status['until_gamets'] ?? null) !== ($travel ? null : $run['occurrence']['ends_at'])) {
            throw new GameRpcException('The game reported a different schedule actor, marker, mode or deadline.');
        }
    }

    /** Deduces the local ID from the native full ID for regular and light plugins. */
    public static function matchesLocalId(mixed $rid, string $local): bool
    {
        if (!is_string($rid) || preg_match('/\A[0-9A-F]{8}\z/', $rid) !== 1 || str_starts_with($rid, 'FF')) {
            return false;
        }
        $width = str_starts_with($rid, 'FE') ? 3 : 6;
        return hexdec(substr($rid, -$width)) === hexdec($local);
    }

    /** Publishes only native evidence under the occurrence DAO's current-load fence. */
    private function finish(array $scope, array $run, bool $stay): string
    {
        $o = $run['occurrence'];
        $occurrences = new NpcScheduleOccurrenceDAO($this->connection);
        $sample = $run['observed_arrival'];
        $settled = $stay
            ? $occurrences->recordNativeStay($scope['playthrough_id'], $o['character_id'], $o['token'],
                $scope['session_id'], $o['revision'], $sample, $scope['gamets'])
            : $occurrences->recordNativeArrival($scope['playthrough_id'], $o['character_id'], $o['token'],
                $scope['session_id'], $o['revision'], $sample, $sample);
        $this->forget($scope['playthrough_id']);
        return $settled['outcome'] === NpcScheduleOccurrenceDAO::ACCEPTED
            ? ($stay ? 'stayed' : 'arrived') : $settled['reason'];
    }

    /** Writes the phase before a potentially ambiguous native operation. */
    private function save(array $scope, array $run): void
    {
        $this->connection->executeStatement(
            'INSERT INTO core_npc_schedule_execution (playthrough_id, session_id, execution) VALUES (?, ?, ?) '
            . 'ON CONFLICT (playthrough_id) DO UPDATE SET session_id = EXCLUDED.session_id, execution = EXCLUDED.execution',
            [$scope['playthrough_id'], $scope['session_id'], json_encode($run, JSON_THROW_ON_ERROR)]
        );
    }

    /** Removes settled or invalidated authority without changing the authored definition. */
    private function forget(string $playthroughId): void
    {
        $this->connection->executeStatement('DELETE FROM core_npc_schedule_execution WHERE playthrough_id = ?', [$playthroughId]);
    }
}
