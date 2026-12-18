<?php

/**
 * Decides and records, exactly once per revision, what became of an NPC's meeting with the player.
 *
 * A meeting is a one-time Stay with meeting 'player'. Its outcome is 'met'
 * (the player came), 'no_show' (the NPC waited the whole window and the
 * player never came) or 'npc_missed' (the NPC did not get there). It is
 * stored on the schedule row, which is the exactly-once marker, and in the
 * same transaction becomes an editor.event addressed to the NPC (so it knows
 * at once) and a private memory (source_type schedule_outcome), so it keeps
 * remembering. Nothing here calls the game, a model or a plugin hook.
 *
 * The schedule runner records 'met' as soon as it sees the NPC waiting at the
 * place with the player there, or the NPC following the player from the
 * meeting time on; the Stay still runs to its planned end. Every other meeting is decided after its
 * window ends, by closeDue() at the end of each npc-schedule run, from what
 * the server already stored: the occurrence the runner recorded, dialogue
 * with the NPC inside the window and the player's location events, matched
 * one way against the place hierarchy. When the game refused to move a
 * distant NPC to the place because the player was already there, a missed
 * meeting is told without blame ("I could not reach ...").
 */
declare(strict_types=1);

namespace Chim\Managers\ScheduleManager;

use Chim\Core\DbManager\Dao\NpcScheduleDAO;
use Chim\Core\DbManager\Dao\PlaythroughDAO;
use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\ContextEvent;
use Chim\Core\Entities\System\Location;
use Chim\Core\Entities\System\Memory;
use Chim\Lib\PlayerName;
use Chim\Lib\SoftFailure;
use Chim\Managers\ContextManager\ContextEventType;
use Chim\Managers\WorldManager\WorldManager;
use DateTimeImmutable;
use DateTimeZone;
use Throwable;

final class ScheduleOutcome
{
    public const MET = 'met';
    public const NO_SHOW = 'no_show';
    public const NPC_MISSED = 'npc_missed';

    // core_memory.source_type of the NPC's copy; source_key is
    // "{schedule_id}:{travel_starts_at}:{arrives_at}:{ends_at}:{destination_location_id}:{character_id}", one per appointment.
    public const MEMORY_SOURCE = 'schedule_outcome';
    // context_metadata.source of the editor.event.
    public const EVENT_SOURCE = 'schedule';

    // What the schedule runner saw: the NPC waiting at the place with the player there, the NPC following the
    // player, or the game refusing to move the distant NPC to the place because the player was near it.
    public const HINT_SEEN = 'seen';
    public const HINT_FOLLOWER = 'follower';
    public const HINT_UNREACHABLE = 'unreachable';
    // The game ended a Stay this run had seen the NPC holding at the place (for example when the player walked up).
    public const HINT_STAYED = 'stayed';

    // Meetings closed per run, oldest window first, and rows read to find them.
    private const CLOSE_LIMIT = 20;
    private const CANDIDATE_LIMIT = 200;

    /**
     * Decides one meeting from the runner's hint and the stored evidence, and records it; false when nothing was written.
     *
     * Seen hints, and follower hints from the meeting time on, decide 'met'
     * at once, inside the window. A stayed hint ($stayedAt is when the run
     * first saw the NPC holding at the place) decides 'met' inside the window
     * when the player was at the place since then. Any other decision waits
     * until the window has ended.
     *
     * @param array<string, mixed> $schedule A row as NpcScheduleDAO returns it.
     */
    public static function close(string $play, string $session, array $schedule, int $now, ?string $hint = null, ?int $stayedAt = null): bool
    {
        if (($schedule['meeting'] ?? null) !== NpcScheduleDAO::MEETING_PLAYER || ($schedule['meeting_outcome'] ?? null) !== null) {
            return false;
        }
        $window = self::window($schedule);
        if ($window === null) {
            return false;
        }
        // A follower only counts as met once the meeting time has come: it may still be dismissed before then.
        $early = $hint === self::HINT_SEEN || ($hint === self::HINT_FOLLOWER && $now >= $window['arrives_at']);
        if ($hint === self::HINT_STAYED && $stayedAt !== null && $now < $window['ends_at']) {
            if (!self::playerWasAt($play, $schedule['destination_location_id'], max($stayedAt, $window['arrives_at']), $now + 1)) {
                return false;
            }
            $early = true;
        }
        if ($early ? $now < $window['travel_starts_at'] : $now < $window['ends_at']) {
            return false;
        }
        if ($early) {
            $outcome = self::MET;
        } else {
            [$outcome, $evidence] = self::decide($play, $schedule, $window, $hint === self::HINT_STAYED ? $stayedAt : null);
            $hint = $evidence ?? $hint;
        }
        $place = Location::findRow($schedule['destination_location_id'])['name'] ?? null;

        return self::record($play, $session, $schedule, $outcome, min($now, $window['ends_at']),
            self::text($outcome, is_string($place) && $place !== '' ? $place : 'the agreed place', $window, $hint));
    }

    /**
     * Closes the player meetings whose window has ended and that no schedule run still owns, oldest first; returns how many were written.
     *
     * A meeting the runner is still reconciling (its execution row names this
     * schedule and revision) is left to the runner. A failure on one meeting
     * is logged and the others go on.
     */
    public static function closeDue(string $play, string $session, int $now): int
    {
        $rows = Database::getEntityManager()->getConnection()->fetchAllAssociative(
            "SELECT s.schedule_id, s.character_id, s.revision, s.kind, s.destination_location_id, s.arrive_minute,
                    s.travel_minutes, s.duration_minutes, s.recurrence, s.meeting, s.meeting_outcome
               FROM core_npc_schedule s
              WHERE s.playthrough_id = ? AND s.enabled AND s.meeting = ? AND s.meeting_outcome IS NULL
                AND NOT EXISTS (SELECT 1 FROM core_npc_schedule_execution e
                    WHERE e.playthrough_id = s.playthrough_id AND e.character_id = s.character_id
                    AND (e.execution->'occurrence'->>'schedule_id')::bigint = s.schedule_id
                    AND (e.execution->'occurrence'->>'revision')::bigint = s.revision)
              ORDER BY s.schedule_id LIMIT " . self::CANDIDATE_LIMIT,
            [$play, NpcScheduleDAO::MEETING_PLAYER]
        );
        $due = [];
        foreach ($rows as $row) {
            $schedule = ['schedule_id' => (int) $row['schedule_id'], 'character_id' => (int) $row['character_id'],
                'revision' => (int) $row['revision'], 'kind' => $row['kind'], 'destination_location_id' => (int) $row['destination_location_id'],
                'arrive_minute' => (int) $row['arrive_minute'], 'travel_minutes' => (int) $row['travel_minutes'],
                'duration_minutes' => (int) $row['duration_minutes'], 'recurrence' => $row['recurrence'],
                'meeting' => $row['meeting'], 'meeting_outcome' => null];
            $window = self::window($schedule);
            if ($window !== null && $window['ends_at'] <= $now) {
                $due[] = ['ends' => $window['ends_at'], 'schedule' => $schedule];
            }
        }
        usort($due, static fn (array $a, array $b): int => [$a['ends'], $a['schedule']['schedule_id']] <=> [$b['ends'], $b['schedule']['schedule_id']]);
        $written = 0;
        foreach (array_slice($due, 0, self::CLOSE_LIMIT) as $entry) {
            try {
                $written += (int) self::close($play, $session, $entry['schedule'], $now);
            } catch (Throwable $exception) {
                SoftFailure::log('ScheduleOutcome', 'Closing a meeting with the player', $exception);
            }
        }

        return $written;
    }

    /**
     * Stores the outcome on the schedule row, then the NPC's memory and editor.event, in one transaction; false when it was already decided.
     *
     * The write is fenced like the occurrence DAO's native writes: the
     * playthrough must be the active one with exactly this load session, so
     * no save, load or switch can slip between the check and the write. The
     * memory is keyed by the appointment (its window and place), not the
     * revision: when the NPC already remembers this appointment (a load kept
     * the memory but restored the row undecided), no second event is written.
     *
     * @param array<string, mixed> $schedule
     */
    public static function record(string $play, string $session, array $schedule, string $outcome, int $gamets, string $text): bool
    {
        $npc = $schedule['character_id'];
        $fenced = PlaythroughDAO::withActivePlaythrough($play, static function () use ($play, $session, $schedule, $outcome, $gamets, $text, $npc): bool {
            if (!PlaythroughDAO::companionCommentSessionMatches($play, $session)) {
                return false;
            }
            $stored = (new NpcScheduleDAO(Database::getEntityManager()->getConnection()))
                ->recordMeetingOutcome($play, $npc, $schedule['schedule_id'], $schedule['revision'], $outcome, $gamets);
            if ($stored === null) {
                return false;
            }
            $window = self::window($schedule);
            $appointment = $window === null ? "r{$schedule['revision']}"
                : "{$window['travel_starts_at']}:{$window['arrives_at']}:{$window['ends_at']}:{$schedule['destination_location_id']}";
            $added = Memory::recordCopies([[
                'playthrough_id' => $play,
                'gamets' => $gamets,
                'gametm' => 0,
                'source_type' => self::MEMORY_SOURCE,
                'source_key' => "{$schedule['schedule_id']}:{$appointment}:{$npc}",
                'source_id' => $schedule['schedule_id'],
                'owner_character_id' => $npc,
                'character_ids' => [$npc],
                'location_id' => $schedule['destination_location_id'],
                'text' => $text,
                'tags' => '',
            ]]);
            if ($added > 0) {
                ContextEvent::record($play, ContextEventType::EditorEvent->value, $gamets, 0, null,
                    [['character_id' => $npc, 'role' => 'recipient']], null, [], ['text' => $text], ['source' => self::EVENT_SOURCE],
                    null, null, new DateTimeImmutable('now', new DateTimeZone('UTC')));
            }

            return true;
        });

        return $fenced['outcome'] === PlaythroughDAO::ACCEPTED && $fenced['result'] === true;
    }

    /**
     * Returns what the NPC remembers of the meeting, in the first person, naming the player.
     *
     * @param array{arrives_at: int, ends_at: int} $window
     */
    public static function text(string $outcome, string $place, array $window, ?string $hint = null): string
    {
        $player = PlayerName::forDisplay();

        return match (true) {
            $outcome === self::MET && $hint === self::HINT_FOLLOWER => "I was with {$player} when we were due to meet at {$place}.",
            $outcome === self::MET => "{$player} came to meet me at {$place} as we agreed.",
            $outcome === self::NO_SHOW => "I waited at {$place} from " . WorldManager::clock($window['arrives_at'])['time']
                . ' to ' . WorldManager::clock($window['ends_at'])['time'] . ", but {$player} never came.",
            $hint === self::HINT_UNREACHABLE => "I could not reach {$place} in time to meet {$player}.",
            default => "I did not make it to {$place} to meet {$player}.",
        };
    }

    /**
     * Decides an ended meeting from stored evidence only; returns the outcome and, when it came from a follower, HINT_FOLLOWER.
     *
     * Dialogue with the NPC inside the window always counts as meeting, and
     * so does a run that the game ended because the NPC was following the
     * player (follower_at). The player's location inside the place counts
     * only from when the NPC was there: the earliest of its proven arrival,
     * $stayedAt and the occurrence's seen_at, when a run saw it holding the
     * Stay that the game later ended (as when the player walked up), and only
     * until that run ended (left_at) when the Stay was never completed. An NPC
     * that was there without either is 'no_show'; one that never got there,
     * even if sent while the player waited, is 'npc_missed'.
     *
     * @param array<string, mixed> $schedule
     * @param array{day: int, arrives_at: int, ends_at: int} $window
     * @return array{0: string, 1: string|null}
     */
    private static function decide(string $play, array $schedule, array $window, ?int $stayedAt = null): array
    {
        $occurrence = Database::getEntityManager()->getConnection()->fetchAssociative(
            "SELECT state, arrived_at, seen_at, left_at, follower_at FROM core_npc_schedule_occurrence
              WHERE playthrough_id = ? AND character_id = ? AND schedule_id = ? AND revision = ? AND day = ? AND state <> 'cancelled'
              ORDER BY occurrence_id DESC LIMIT 1",
            [$play, $schedule['character_id'], $schedule['schedule_id'], $schedule['revision'], $window['day']]
        );
        if (ContextEvent::spokeWithBetween($play, $schedule['character_id'], $window['arrives_at'], $window['ends_at'])) {
            return [self::MET, null];
        }
        // As in close(), a follower counts only from the meeting time: one dismissed before then never met the player.
        if ($occurrence !== false && $occurrence['follower_at'] !== null
            && (int) $occurrence['follower_at'] >= $window['arrives_at'] && (int) $occurrence['follower_at'] < $window['ends_at']) {
            return [self::MET, self::HINT_FOLLOWER];
        }
        $seen = [];
        if ($stayedAt !== null) {
            $seen[] = $stayedAt;
        }
        foreach (['arrived_at', 'seen_at'] as $column) {
            if ($occurrence !== false && $occurrence[$column] !== null) {
                $seen[] = (int) $occurrence[$column];
            }
        }
        if ($seen === []) {
            return [self::NPC_MISSED, null];
        }
        $from = max(min($seen), $window['arrives_at']);
        $to = $window['ends_at'];
        // Seen holding a Stay the game later ended (left_at), with no completed Stay: the NPC was gone from then on.
        if ($stayedAt === null && $occurrence !== false && $occurrence['arrived_at'] === null && $occurrence['left_at'] !== null) {
            $to = min($to, (int) $occurrence['left_at'] + 1);
        }
        if ($from < $to && self::playerWasAt($play, $schedule['destination_location_id'], $from, $to)) {
            return [self::MET, null];
        }

        return [self::NO_SHOW, null];
    }

    /**
     * Tells whether the player was inside the place at some time in [$from, $to), from the location events.
     */
    private static function playerWasAt(string $play, int $destination, int $from, int $to): bool
    {
        $places = ContextEvent::locationIdsBetween($play, $from, $to);
        $before = ContextEvent::findLocationIdAt($play, $from, PHP_INT_MAX);
        if ($before !== null) {
            $places[] = $before;
        }
        foreach (array_unique($places) as $place) {
            if (Location::isWithin($place, $destination)) {
                return true;
            }
        }

        return false;
    }

    /**
     * Returns the one window of a meeting's once: rule, or null when the rule is not a single date.
     *
     * @param array<string, mixed> $schedule
     * @return array{day: int, kind: string, travel_starts_at: int, arrives_at: int, ends_at: int}|null
     */
    private static function window(array $schedule): ?array
    {
        if (preg_match('/\Aonce:(\d{4}-\d\d-\d\d)\z/', (string) $schedule['recurrence'], $date) !== 1) {
            return null;
        }

        return ScheduleClock::occurrence($schedule, WorldManager::dayForDate($date[1]), WorldManager::startOffset());
    }
}
