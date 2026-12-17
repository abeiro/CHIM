<?php

/**
 * Reads, writes and checks schedules for one NPC in one playthrough.
 *
 * A schedule is found only with its exact owner: the playthrough UUID and the
 * character it was written for; another owner reads as not_found. Rows are
 * not part of saves (loading an older save keeps them, as it keeps authored
 * relationships), have no foreign keys and are never deleted. Writes of one
 * character made through this DAO are serialized by an advisory lock, so two
 * edits cannot both pass the overlap and count checks; they take no row lock
 * on the playthrough, the NPC or the location, and so never wait for a save
 * or load. A schedule whose NPC, playthrough or destination went away
 * meanwhile is not removed; checkUse() reports it as unusable when read.
 */
declare(strict_types=1);

namespace Chim\Core\DbManager\Dao;

use Chim\Managers\ScheduleManager\ScheduleClock;
use Chim\Managers\ScheduleManager\ScheduleRule;
use Chim\Managers\WorldManager\WorldManager;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\ParameterType;
use InvalidArgumentException;

final class NpcScheduleDAO
{
    public const ACCEPTED = 'accepted';
    public const REJECTED = 'rejected';

    public const NAME_MAX_LENGTH = 80;
    // Schedules one NPC may have in one playthrough, disabled ones included.
    public const MAX_PER_CHARACTER = 12;
    // A one-time Stay that waits for the player; the only meeting a writer may set.
    public const MEETING_PLAYER = 'player';
    // What became of a meeting, decided once per revision by ScheduleOutcome.
    public const MEETING_OUTCOMES = ['met', 'no_show', 'npc_missed'];

    // Every write sends all of these, and nothing else.
    private const FIELDS = ['name', 'kind', 'destination_location_id', 'arrive_minute', 'travel_minutes', 'duration_minutes', 'enabled'];
    private const COLUMNS = 'schedule_id, playthrough_id, character_id, revision, name, kind, destination_location_id, '
        . 'destination_key, arrive_minute, travel_minutes, duration_minutes, enabled, origin, recurrence, '
        . 'meeting, meeting_outcome, meeting_outcome_at';
    // A change to any of these makes a meeting a new appointment, so its earlier outcome no longer applies.
    public const MEETING_TERMS = ['kind', 'destination_location_id', 'arrive_minute', 'travel_minutes', 'duration_minutes', 'recurrence', 'meeting'];

    // Only the canonical lowercase form; PostgreSQL would also accept braces, upper case or no dashes.
    private const UUID_PATTERN = '/\A[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\z/';
    // core_npc.character_id is an INTEGER.
    private const CHARACTER_ID_MAX = 2147483647;

    /**
     * Keeps the shared Doctrine connection, so the DAO can also run inside a caller's transaction.
     */
    public function __construct(private readonly Connection $connection)
    {
    }

    /**
     * Returns one schedule of exactly this owner, or not_found.
     *
     * @return array{outcome: string, reason?: string, schedule?: array<string, mixed>}
     * @throws InvalidArgumentException When the owner or the schedule ID is invalid.
     */
    public function read(mixed $playthroughId, mixed $characterId, mixed $scheduleId): array
    {
        $this->checkOwner($playthroughId, $characterId);
        $this->checkScheduleId($scheduleId);
        $row = $this->connection->fetchAssociative(
            'SELECT ' . self::COLUMNS . ' FROM core_npc_schedule '
            . 'WHERE schedule_id = :id AND playthrough_id = :playthrough AND character_id = :character',
            ['id' => $scheduleId, 'playthrough' => $playthroughId, 'character' => $characterId],
            ['id' => ParameterType::INTEGER, 'character' => ParameterType::INTEGER]
        );

        return $row === false ? $this->refused('not_found') : ['outcome' => self::ACCEPTED, 'schedule' => $this->view($row)];
    }

    /**
     * Returns every schedule of exactly this owner, at most MAX_PER_CHARACTER, by arrival minute and then ID.
     *
     * The cap is for display only. A row written around this DAO could push
     * the owner past it, so write() counts and checks overlaps against every
     * row of the owner, never against this list.
     *
     * @return list<array<string, mixed>>
     * @throws InvalidArgumentException When the owner is invalid.
     */
    public function listForCharacter(mixed $playthroughId, mixed $characterId): array
    {
        $this->checkOwner($playthroughId, $characterId);
        $rows = $this->connection->fetchAllAssociative(
            'SELECT ' . self::COLUMNS . ' FROM core_npc_schedule WHERE playthrough_id = :playthrough AND character_id = :character '
            . 'ORDER BY arrive_minute, schedule_id LIMIT ' . self::MAX_PER_CHARACTER,
            ['playthrough' => $playthroughId, 'character' => $characterId],
            ['character' => ParameterType::INTEGER]
        );

        return array_map(fn (array $row): array => $this->view($row), $rows);
    }

    /**
     * Writes a schedule: a new one when $scheduleId is null, else a change of that schedule at $expectedRevision.
     *
     * Every value is checked as given before the database is touched, and an
     * invalid one throws. Then, under the character's lock:
     * - a new schedule needs its playthrough and NPC to exist (not_found) and
     *   room under MAX_PER_CHARACTER (limit_reached), and starts at revision 1;
     * - a change needs the schedule with exactly this owner (not_found) and
     *   its current revision (stale_revision, even for the same values). The
     *   same values are accepted with changed false and nothing written;
     *   otherwise the revision moves on by exactly 1 (revision_exhausted at
     *   the largest BIGINT);
     * - the destination must be a named, placed location this playthrough
     *   sees (invalid_destination); its stable key is stored with it;
     * - a change that keeps the destination ID while the location no longer
     *   qualifies (invalid_destination) or now has another stable key
     *   (destination_changed, with the location as it is now) may only
     *   switch an enabled schedule off with every other field unchanged, or
     *   change nothing; both keep the stored key. The ID never takes the new
     *   key silently: $rebindKey must name it, deliberately, and is refused
     *   as destination_changed when it is not the key the location has now;
     * - an enabled schedule must not overlap the travel or activity window of
     *   any other enabled schedule of the same NPC, midnight rollover
     *   included (overlap, with conflict_schedule_id);
     * - a meeting must be a Stay with a once: rule (meeting_rules). A write
     *   without the meeting key keeps the row's meeting, as an omitted
     *   recurrence keeps the row's rule.
     * A written change keeps a meeting's outcome only when its kind, times,
     * destination, rule and meeting stay the same (switching it off or
     * renaming it); otherwise the outcome is cleared with the new revision.
     * A change that is written also cancels, as superseded, the open
     * occurrence reserved from an older revision of the schedule.
     *
     * @param array<string, mixed> $fields
     * @return array{outcome: string, reason?: string, changed?: bool, schedule?: array<string, mixed>, destination?: array{location_id: int, name: string, key: string}, conflict_schedule_id?: int}
     * @throws InvalidArgumentException When the owner, a field, the ID, the revision or the rebind key is invalid.
     */
    public function write(
        mixed $playthroughId,
        mixed $characterId,
        mixed $scheduleId,
        mixed $fields,
        mixed $expectedRevision,
        mixed $rebindKey = null,
        string $origin = 'author'
    ): array {
        $this->checkOwner($playthroughId, $characterId);
        $values = $this->checkFields($fields);
        if ($scheduleId !== null) {
            $this->checkScheduleId($scheduleId);
            if (!is_int($expectedRevision) || $expectedRevision < 1) {
                throw new InvalidArgumentException('The expected schedule revision must be a positive integer.');
            }
        }
        if ($rebindKey !== null && ($scheduleId === null || !is_string($rebindKey) || $rebindKey === '')) {
            throw new InvalidArgumentException('A destination rebind key must be a non-empty string, given only for a change.');
        }

        return $this->connection->transactional(function () use ($playthroughId, $characterId, $scheduleId, $values, $expectedRevision, $rebindKey, $origin): array {
            $this->lockCharacter($characterId);
            $owner = ['playthrough' => $playthroughId, 'character' => $characterId];

            $current = null;
            if ($scheduleId === null) {
                if (!$this->ownerExists($owner)) {
                    return $this->refused('not_found');
                }
                $count = (int) $this->connection->fetchOne(
                    'SELECT COUNT(*) FROM core_npc_schedule WHERE playthrough_id = :playthrough AND character_id = :character',
                    $owner,
                    ['character' => ParameterType::INTEGER]
                );
                if ($count >= self::MAX_PER_CHARACTER) {
                    return $this->refused('limit_reached');
                }
            } else {
                $row = $this->connection->fetchAssociative(
                    'SELECT ' . self::COLUMNS . ' FROM core_npc_schedule '
                    . 'WHERE schedule_id = :id AND playthrough_id = :playthrough AND character_id = :character FOR UPDATE',
                    $owner + ['id' => $scheduleId],
                    ['id' => ParameterType::INTEGER, 'character' => ParameterType::INTEGER]
                );
                if ($row === false) {
                    return $this->refused('not_found');
                }
                $current = $this->view($row);
                if ($current['revision'] !== $expectedRevision) {
                    return $this->refused('stale_revision') + ['schedule' => $current];
                }
            }

            // Older editors omit recurrence, including when toggling an existing plan.
            $values['recurrence'] ??= $current['recurrence'] ?? 'daily';
            // A writer that does not know meetings (an older editor, a toggle) keeps the row's meeting as it is.
            if (!array_key_exists('meeting', $values)) {
                $values['meeting'] = $current['meeting'] ?? null;
            }
            if ($values['meeting'] !== null && ($values['kind'] !== 'stay' || !str_starts_with($values['recurrence'], 'once:'))) {
                return $this->refused('meeting_rules') + ($current === null ? [] : ['schedule' => $current]);
            }
            $destination = $this->destination($playthroughId, $values['destination_location_id']);
            if ($rebindKey !== null && ($destination === null || $destination['key'] !== $rebindKey)) {
                return $this->refused('destination_changed') + ['schedule' => $current]
                    + ($destination === null ? [] : ['destination' => $destination]);
            }
            if ($rebindKey === null && $current !== null && $values['destination_location_id'] === $current['destination_location_id']
                && ($destination === null || $destination['key'] !== $current['destination_key'])) {
                // Only switching off, or changing nothing, keeps the key the schedule was written for.
                $switchOff = $current['enabled'] && !$values['enabled'];
                if (!$this->sameValues($current, $switchOff ? ['enabled' => true] + $values : $values)) {
                    return $this->refused($destination === null ? 'invalid_destination' : 'destination_changed') + ['schedule' => $current]
                        + ($destination === null ? [] : ['destination' => $destination]);
                }
                $destination = ['key' => $current['destination_key']];
            }
            if ($destination === null) {
                return $this->refused('invalid_destination') + ($current === null ? [] : ['schedule' => $current]);
            }
            $values['destination_key'] = $destination['key'];
            if ($current !== null) {
                if ($this->sameValues($current, $values)) {
                    return ['outcome' => self::ACCEPTED, 'changed' => false, 'schedule' => $current];
                }
                // The column is a BIGINT, whose largest value is PHP_INT_MAX; refuse instead of failing in SQL.
                if ($current['revision'] === PHP_INT_MAX) {
                    return $this->refused('revision_exhausted') + ['schedule' => $current];
                }
            }

            if ($values['enabled']) {
                if (str_starts_with($values['recurrence'], 'once:')) {
                    $now = PlaythroughDAO::latestGamets([$playthroughId])[$playthroughId] ?? 0;
                    if (ScheduleClock::occurrenceAt($values, $now, WorldManager::startOffset()) === null) {
                        return $this->refused('expired');
                    }
                }
                // Every enabled row of the owner, uncapped, so no schedule beyond the listing cap escapes the check.
                $enabled = $this->connection->fetchAllAssociative(
                    'SELECT ' . self::COLUMNS . ' FROM core_npc_schedule '
                    . 'WHERE playthrough_id = :playthrough AND character_id = :character AND enabled ORDER BY arrive_minute, schedule_id',
                    $owner,
                    ['character' => ParameterType::INTEGER]
                );
                foreach (array_map(fn (array $row): array => $this->view($row), $enabled) as $other) {
                    if ($other['schedule_id'] !== $scheduleId && ScheduleClock::overlaps($values, $other)) {
                        return $this->refused('overlap') + ['conflict_schedule_id' => $other['schedule_id']];
                    }
                }
            }

            // A manual edit takes ownership, so AI cannot revert it later.
            $values['origin'] = $origin;
            $stored = $this->store($owner, $scheduleId, $current, $values);
            if ($current !== null) {
                // An occurrence reserved from the older revision ends here, under the same lock, instead of running beside the new one.
                $this->connection->executeStatement(
                    "UPDATE core_npc_schedule_occurrence SET state = 'cancelled', cancel_reason = 'superseded' "
                    . 'WHERE schedule_id = :id AND playthrough_id = :playthrough AND character_id = :character '
                    . "AND revision <> :revision AND state IN ('reserved', 'deferred', 'dispatched')",
                    $owner + ['id' => $scheduleId, 'revision' => $stored['revision']],
                    ['id' => ParameterType::INTEGER, 'character' => ParameterType::INTEGER, 'revision' => ParameterType::INTEGER]
                );
            }

            return ['outcome' => self::ACCEPTED, 'changed' => true, 'schedule' => $stored];
        });
    }

    /**
     * Takes the character's schedule lock until the caller's transaction ends.
     *
     * Every schedule write and every occurrence reservation of the character
     * holds it, so a reservation checks the revision it reserves while no
     * write can change it. It must run inside a transaction.
     */
    public function lockCharacter(int $characterId): void
    {
        $this->connection->executeStatement(
            "SELECT pg_advisory_xact_lock(hashtext('chim.npc_schedule'), :character)",
            ['character' => $characterId],
            ['character' => ParameterType::INTEGER]
        );
    }

    /**
     * Stores what became of one meeting revision, once: returns the stored schedule, or null when it was already decided.
     *
     * Under the character's lock, so it must run inside a transaction. Only a
     * meeting row of exactly this owner and revision that has no outcome yet
     * is written; a later revision, another owner or a second writer gets
     * null and writes nothing. That null is the exactly-once marker for the
     * NPC's memory of the meeting.
     *
     * @return array<string, mixed>|null
     * @throws InvalidArgumentException When the owner, the ID, the revision, the outcome or the game time is invalid.
     */
    public function recordMeetingOutcome(string $playthroughId, int $characterId, int $scheduleId, int $revision, string $outcome, int $gamets): ?array
    {
        $this->checkOwner($playthroughId, $characterId);
        $this->checkScheduleId($scheduleId);
        if ($revision < 1 || $gamets < 0 || !in_array($outcome, self::MEETING_OUTCOMES, true)) {
            throw new InvalidArgumentException('A meeting outcome needs a revision, a game time and one of: ' . implode(', ', self::MEETING_OUTCOMES) . '.');
        }
        $this->lockCharacter($characterId);
        $row = $this->connection->fetchAssociative(
            'UPDATE core_npc_schedule SET meeting_outcome = :outcome, meeting_outcome_at = :gamets '
            . 'WHERE schedule_id = :id AND playthrough_id = :playthrough AND character_id = :character AND revision = :revision '
            . 'AND meeting IS NOT NULL AND meeting_outcome IS NULL RETURNING ' . self::COLUMNS,
            ['outcome' => $outcome, 'gamets' => $gamets, 'id' => $scheduleId, 'playthrough' => $playthroughId,
                'character' => $characterId, 'revision' => $revision],
            ['gamets' => ParameterType::INTEGER, 'id' => ParameterType::INTEGER, 'character' => ParameterType::INTEGER,
                'revision' => ParameterType::INTEGER]
        );

        return $row === false ? null : $this->view($row);
    }

    /**
     * Tells whether a schedule revision looked usable when it was read, and returns it with its destination.
     *
     * This is an advisory read, not a guard: it runs two statements (the
     * schedule with its playthrough and NPC, then the destination) outside
     * any transaction of its own and takes no lock, so the answer may already
     * be out of date when it returns, and the two reads may even see
     * different moments. Acting on it safely needs the integration
     * prerequisites in the ScheduleManager README. It requires: the schedule
     * with exactly this owner (not_found); the
     * playthrough to be the active one (inactive_playthrough); the NPC to exist
     * with metadata.active the JSON boolean true (character_inactive); the
     * same revision (stale_revision, so an occurrence planned from an older
     * revision is never used beside the new one); the schedule enabled
     * (disabled); and a destination that is still named, placed, seen by this
     * playthrough (destination_unavailable) and the same location it was
     * written for (destination_changed).
     *
     * @return array{usable: bool, reason?: string, schedule?: array<string, mixed>, destination?: array{location_id: int, name: string, key: string}}
     * @throws InvalidArgumentException When the owner, the ID or the revision is invalid.
     */
    public function checkUse(mixed $playthroughId, mixed $characterId, mixed $scheduleId, mixed $revision): array
    {
        $this->checkOwner($playthroughId, $characterId);
        $this->checkScheduleId($scheduleId);
        if (!is_int($revision) || $revision < 1) {
            throw new InvalidArgumentException('The schedule revision must be a positive integer.');
        }
        $row = $this->connection->fetchAssociative(
            'SELECT s.schedule_id, s.playthrough_id, s.character_id, s.revision, s.name, s.kind, s.destination_location_id, '
            . 's.destination_key, s.arrive_minute, s.travel_minutes, s.duration_minutes, s.enabled, s.origin, s.recurrence, '
            . 's.meeting, s.meeting_outcome, s.meeting_outcome_at, '
            . 'COALESCE(p.active, FALSE) AS playthrough_active, '
            . "COALESCE(jsonb_typeof(n.metadata) = 'object' AND n.metadata -> 'active' = 'true'::jsonb, FALSE) AS character_active "
            . 'FROM core_npc_schedule s '
            . 'LEFT JOIN core_playthrough p ON p.playthrough_id = s.playthrough_id '
            . 'LEFT JOIN core_npc n ON n.character_id = s.character_id '
            . 'WHERE s.schedule_id = :id AND s.playthrough_id = :playthrough AND s.character_id = :character',
            ['id' => $scheduleId, 'playthrough' => $playthroughId, 'character' => $characterId],
            ['id' => ParameterType::INTEGER, 'character' => ParameterType::INTEGER]
        );
        if ($row === false) {
            return ['usable' => false, 'reason' => 'not_found'];
        }
        $schedule = $this->view($row);
        $reason = match (true) {
            !$this->connection->convertToPHPValue($row['playthrough_active'], 'boolean') => 'inactive_playthrough',
            !$this->connection->convertToPHPValue($row['character_active'], 'boolean') => 'character_inactive',
            $schedule['revision'] !== $revision => 'stale_revision',
            !$schedule['enabled'] => 'disabled',
            default => null,
        };
        $destination = $reason === null ? $this->destination($playthroughId, $schedule['destination_location_id']) : null;
        if ($reason === null && $destination === null) {
            $reason = 'destination_unavailable';
        } elseif ($reason === null && $destination['key'] !== $schedule['destination_key']) {
            $reason = 'destination_changed';
        }

        return $reason === null
            ? ['usable' => true, 'schedule' => $schedule, 'destination' => $destination]
            : ['usable' => false, 'reason' => $reason, 'schedule' => $schedule];
    }

    /**
     * Returns bounded, stable candidates for this exact authored destination and revision.
     * The catalogue cannot prove persistence or marker base; native apply must qualify the reference.
     * The worker still binds its call and any resulting write to the live load and occurrence.
     *
     * @return list<array{plugin: string, refid: string}>
     */
    public function markerCandidates(string $playthroughId, int $characterId, int $scheduleId, int $revision): array
    {
        $use = $this->checkUse($playthroughId, $characterId, $scheduleId, $revision);
        if (!$use['usable']) {
            return [];
        }
        if (!str_starts_with($use['schedule']['destination_key'], 'game:')) {
            // Match only exterior markers inside the authored place, never a neighbouring cell or another save.
            return $this->connection->fetchAllAssociative(
                "SELECT m.plugin, m.baseid AS refid FROM core_location l
                    JOIN core_location_marker m ON m.worldspace_id = l.map_worldspace_id
                    WHERE l.location_id = ? AND l.position_source = 'manual'
                    AND (l.kind = 'curated' OR (l.kind = 'player' AND l.playthrough_id = ?))
                    AND NOT m.disabled AND m.interior = false AND m.baseid <> '00000000'
                    AND (m.x - l.map_x)^2 + (m.y - l.map_y)^2 <= l.radius^2
                    GROUP BY m.plugin, m.baseid
                    ORDER BY min((m.x - l.map_x)^2 + (m.y - l.map_y)^2), m.plugin, m.baseid LIMIT 8",
                [$use['schedule']['destination_location_id'], $playthroughId]
            );
        }
        $candidates = $this->connection->fetchAllAssociative(
            'SELECT DISTINCT m.plugin, m.baseid AS refid FROM core_location_marker m '
            . 'JOIN core_location l ON l.location_id = m.location_id '
            . 'JOIN core_npc_schedule s ON s.destination_location_id = l.location_id '
            . 'WHERE s.playthrough_id = :playthrough AND s.character_id = :character '
            . 'AND s.schedule_id = :schedule AND s.revision = :revision AND s.enabled '
            . "AND l.kind = 'game' AND s.destination_key = ('game:' || l.plugin || ':' || l.baseid) "
            . "AND s.destination_key = :destination AND NOT m.disabled AND m.baseid <> '00000000' "
            . 'ORDER BY plugin, refid LIMIT 8',
            [
                'playthrough' => $playthroughId,
                'character' => $characterId,
                'schedule' => $scheduleId,
                'revision' => $revision,
                'destination' => $use['schedule']['destination_key'],
            ]
        );

        return $candidates;
    }

    /**
     * Inserts a new schedule at revision 1, or replaces a locked one at the next revision, and returns what is stored.
     *
     * @param array{playthrough: string, character: int} $owner
     * @param array<string, mixed>|null $current
     * @param array<string, mixed> $values
     * @return array<string, mixed>
     */
    private function store(array $owner, ?int $scheduleId, ?array $current, array $values): array
    {
        $types = ['enabled' => ParameterType::BOOLEAN, 'revision' => ParameterType::INTEGER];
        if ($current === null) {
            $row = $this->connection->fetchAssociative(
                'INSERT INTO core_npc_schedule (playthrough_id, character_id, revision, name, kind, destination_location_id, '
                . 'destination_key, arrive_minute, travel_minutes, duration_minutes, enabled, origin, recurrence, meeting) VALUES (:playthrough, :character, '
                . ':revision, :name, :kind, :destination_location_id, :destination_key, :arrive_minute, :travel_minutes, '
                . ':duration_minutes, :enabled, :origin, :recurrence, :meeting) RETURNING ' . self::COLUMNS,
                $owner + $values + ['revision' => 1],
                $types + ['character' => ParameterType::INTEGER]
            );

            return $this->view($row);
        }
        // Switching a meeting off or renaming it keeps its outcome; a new time, place or rule is a new appointment.
        $keep = $this->sameValues($current, array_intersect_key($values, array_flip(self::MEETING_TERMS)));
        $row = $this->connection->fetchAssociative(
            'UPDATE core_npc_schedule SET revision = :revision, name = :name, kind = :kind, '
            . 'destination_location_id = :destination_location_id, destination_key = :destination_key, '
            . 'arrive_minute = :arrive_minute, travel_minutes = :travel_minutes, duration_minutes = :duration_minutes, '
            . 'enabled = :enabled, origin = :origin, recurrence = :recurrence, meeting = :meeting, '
            . 'meeting_outcome = :meeting_outcome, meeting_outcome_at = :meeting_outcome_at WHERE schedule_id = :id RETURNING ' . self::COLUMNS,
            $values + ['revision' => $current['revision'] + 1, 'id' => $scheduleId,
                'meeting_outcome' => $keep ? $current['meeting_outcome'] : null,
                'meeting_outcome_at' => $keep ? $current['meeting_outcome_at'] : null],
            $types + ['id' => ParameterType::INTEGER]
        );

        return $this->view($row);
    }

    /**
     * Returns the destination's name and stable key when it is a named, placed location this playthrough sees; null otherwise.
     *
     * Only a catalog location qualifies, never coordinates: a game location
     * with at least one enabled marker (its key is its plugin and local
     * FormID), or a named place with its own centre that is curated or
     * belongs to exactly this playthrough (its key is its kind and ID).
     *
     * @return array{location_id: int, name: string, key: string}|null
     */
    public function destination(string $playthroughId, int $locationId): ?array
    {
        $row = $this->connection->fetchAssociative(
            'SELECT l.location_id, l.kind, l.plugin, l.baseid, l.name, l.playthrough_id, l.position_source, l.map_worldspace_id, '
            . 'EXISTS (SELECT 1 FROM core_location_marker m WHERE m.location_id = l.location_id AND NOT m.disabled) AS has_marker '
            . 'FROM core_location l WHERE l.location_id = :id',
            ['id' => $locationId],
            ['id' => ParameterType::INTEGER]
        );
        if ($row === false || !is_string($row['name']) || trim($row['name']) === '') {
            return null;
        }
        $namedPlace = $row['position_source'] === 'manual' && $row['map_worldspace_id'] !== null;
        $key = match (true) {
            $row['kind'] === 'game' && is_string($row['plugin']) && is_string($row['baseid'])
                && $this->connection->convertToPHPValue($row['has_marker'], 'boolean') => "game:{$row['plugin']}:{$row['baseid']}",
            $row['kind'] === 'curated' && $row['playthrough_id'] === null && $namedPlace => "curated:{$locationId}",
            $row['kind'] === 'player' && $row['playthrough_id'] === $playthroughId && $namedPlace => "player:{$locationId}",
            default => null,
        };

        return $key === null ? null : ['location_id' => $locationId, 'name' => $row['name'], 'key' => $key];
    }

    /**
     * Tells whether both the playthrough and the NPC exist now; neither is locked.
     *
     * @param array{playthrough: string, character: int} $owner
     */
    private function ownerExists(array $owner): bool
    {
        return $this->connection->fetchOne(
            'SELECT 1 FROM core_playthrough p JOIN core_npc n ON n.character_id = :character WHERE p.playthrough_id = :playthrough',
            $owner,
            ['character' => ParameterType::INTEGER]
        ) !== false;
    }

    /**
     * Checks the schedule's values exactly as given: no trimming, conversion or defaults.
     *
     * @return array{name: string, kind: string, destination_location_id: int, arrive_minute: int, travel_minutes: int, duration_minutes: int, enabled: bool}
     * @throws InvalidArgumentException When a field is missing, unknown or invalid.
     */
    private function checkFields(mixed $fields): array
    {
        if (!is_array($fields)) {
            throw new InvalidArgumentException('The schedule fields must be an object.');
        }
        $keys = array_keys($fields);
        sort($keys);
        $expected = self::FIELDS;
        if (array_key_exists('recurrence', $fields)) {
            ScheduleRule::parse($fields['recurrence']);
            $expected[] = 'recurrence';
        }
        // Optional, like recurrence: null for an ordinary schedule or a meeting with the player. write() checks its kind and rule.
        if (array_key_exists('meeting', $fields)) {
            if ($fields['meeting'] !== null && $fields['meeting'] !== self::MEETING_PLAYER) {
                throw new InvalidArgumentException('A schedule meeting must be null or "' . self::MEETING_PLAYER . '".');
            }
            $expected[] = 'meeting';
        }
        sort($expected);
        if ($keys !== $expected) {
            throw new InvalidArgumentException('A schedule must give exactly: ' . implode(', ', self::FIELDS) . '.');
        }

        $name = $fields['name'];
        // Runs of spaces and edges are not repaired: a name must already be clean, one line and visible.
        if (!is_string($name) || preg_match('/\A[^\p{Cc}\p{Zl}\p{Zp}]{1,' . self::NAME_MAX_LENGTH . '}\z/u', $name) !== 1 || trim($name) === '') {
            throw new InvalidArgumentException('A schedule name must be 1 to ' . self::NAME_MAX_LENGTH . ' characters on one line.');
        }
        if (!in_array($fields['kind'], ScheduleClock::KINDS, true)) {
            throw new InvalidArgumentException('A schedule kind must be one of: ' . implode(', ', ScheduleClock::KINDS) . '.');
        }
        if (!is_int($fields['destination_location_id']) || $fields['destination_location_id'] < 1) {
            throw new InvalidArgumentException('A schedule destination must be a location ID.');
        }
        $this->checkMinutes($fields['arrive_minute'], 0, ScheduleClock::MINUTES_PER_DAY - 1, 'arrive_minute');
        $this->checkMinutes($fields['travel_minutes'], 0, ScheduleClock::TRAVEL_MAX_MINUTES, 'travel_minutes');
        $this->checkMinutes($fields['duration_minutes'], 1, ScheduleClock::MINUTES_PER_DAY - $fields['travel_minutes'], 'duration_minutes');
        if (!is_bool($fields['enabled'])) {
            throw new InvalidArgumentException('A schedule enabled flag must be true or false.');
        }

        return array_intersect_key($fields, array_flip($expected));
    }

    /**
     * Requires a whole number of game minutes within the given bounds.
     *
     * @throws InvalidArgumentException When it is not.
     */
    private function checkMinutes(mixed $value, int $min, int $max, string $field): void
    {
        if (!is_int($value) || $value < $min || $value > $max) {
            throw new InvalidArgumentException("The schedule's {$field} must be an integer from {$min} to {$max}.");
        }
    }

    /**
     * Requires the exact owner: a lowercase playthrough UUID and a core_npc character ID.
     *
     * @throws InvalidArgumentException When either is invalid.
     */
    public function checkOwner(mixed $playthroughId, mixed $characterId): void
    {
        if (!is_string($playthroughId) || preg_match(self::UUID_PATTERN, $playthroughId) !== 1) {
            throw new InvalidArgumentException('A schedule playthrough must be a lowercase UUID.');
        }
        if (!is_int($characterId) || $characterId < 1 || $characterId > self::CHARACTER_ID_MAX) {
            throw new InvalidArgumentException('A schedule character must be a character ID.');
        }
    }

    /**
     * Requires a positive schedule ID.
     *
     * @throws InvalidArgumentException When it is not.
     */
    public function checkScheduleId(mixed $scheduleId): void
    {
        if (!is_int($scheduleId) || $scheduleId < 1) {
            throw new InvalidArgumentException('A schedule ID must be a positive integer.');
        }
    }

    /**
     * Tells whether the stored schedule already has every one of $values, exactly.
     *
     * @param array<string, mixed> $current
     * @param array<string, mixed> $values
     */
    private function sameValues(array $current, array $values): bool
    {
        $stored = array_intersect_key($current, $values);
        ksort($stored);
        ksort($values);

        return $stored === $values;
    }

    /**
     * Returns a refusal that wrote nothing.
     *
     * @return array{outcome: string, reason: string}
     */
    private function refused(string $reason): array
    {
        return ['outcome' => self::REJECTED, 'reason' => $reason];
    }

    /**
     * Turns a stored row into typed values.
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>
     */
    private function view(array $row): array
    {
        return [
            'schedule_id' => (int) $row['schedule_id'],
            'playthrough_id' => (string) $row['playthrough_id'],
            'character_id' => (int) $row['character_id'],
            'revision' => (int) $row['revision'],
            'origin' => $row['origin'],
            'recurrence' => $row['recurrence'],
            'name' => (string) $row['name'],
            'kind' => (string) $row['kind'],
            'destination_location_id' => (int) $row['destination_location_id'],
            'destination_key' => (string) $row['destination_key'],
            'arrive_minute' => (int) $row['arrive_minute'],
            'travel_minutes' => (int) $row['travel_minutes'],
            'duration_minutes' => (int) $row['duration_minutes'],
            'enabled' => (bool) $this->connection->convertToPHPValue($row['enabled'], 'boolean'),
            'meeting' => $row['meeting'] === null ? null : (string) $row['meeting'],
            'meeting_outcome' => $row['meeting_outcome'] === null ? null : (string) $row['meeting_outcome'],
            'meeting_outcome_at' => $row['meeting_outcome_at'] === null ? null : (int) $row['meeting_outcome_at'],
        ];
    }
}
