<?php

/** Stores and retrieves an immutable relationship checkpoint by its exact playthrough and token. */
declare(strict_types=1);

namespace Chim\Core\DbManager\Dao;

use Chim\Core\Entities\Relationships\RelationshipCheckpoint;
use Chim\Core\Entities\Relationships\RelationshipPair;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\ParameterType;
use InvalidArgumentException;
use JsonException;
use stdClass;

final readonly class RelationshipCheckpointDAO
{
    /** Shares the caller's connection and transaction for atomic candidate publication. */
    public function __construct(private Connection $connection)
    {
    }

    /**
     * Inserts once. An identical retry reports identical and leaves the original, including its parent, untouched.
     *
     * $parentToken is stored only for this insert. Null is the empty branch. A parent that is not already
     * a version-one checkpoint of this playthrough inserts nothing; no parent is invented for an older row.
     *
     * @return 'inserted'|'identical'|null
     */
    public function store(string $playthroughId, string $token, RelationshipCheckpoint $state, ?string $parentToken = null): ?string
    {
        if ($parentToken === $token) {
            return null;
        }
        $parameters = [
            'playthrough' => $playthroughId,
            'token' => $token,
            'state' => json_encode($state->payload(), JSON_THROW_ON_ERROR),
            'parent' => $parentToken,
        ];
        if ($this->connection->executeStatement(
            'INSERT INTO core_relationship_checkpoint (token, playthrough_id, version, state, parent_token) '
            . 'SELECT :token, :playthrough, 1, CAST(:state AS JSONB), CAST(:parent AS UUID) '
            . 'WHERE CAST(:parent AS UUID) IS NULL OR EXISTS ('
            . 'SELECT 1 FROM core_relationship_checkpoint existing '
            . 'WHERE existing.token = CAST(:parent AS UUID) AND existing.playthrough_id = :playthrough AND existing.version = 1) '
            . 'ON CONFLICT (token) DO NOTHING',
            $parameters,
            ['parent' => $parentToken === null ? ParameterType::NULL : ParameterType::STRING]
        ) === 1) {
            return 'inserted';
        }
        unset($parameters['parent']);

        return $this->connection->fetchOne(
            'SELECT 1 FROM core_relationship_checkpoint '
            . 'WHERE token = :token AND playthrough_id = :playthrough AND version = 1 AND state = CAST(:state AS JSONB)',
            $parameters
        ) !== false ? 'identical' : null;
    }

    /**
     * Records the effective change inside the same transaction that creates the offer.
     * The caller supplies a newly issued token, and a duplicate must fail that transaction.
     * $source is dialogue_evaluation for the relationships worker and plugin for core()->relationship().
     */
    public function recordChange(
        string $token,
        ?string $parent,
        RelationshipPair $pair,
        array $before,
        array $after,
        string $source = 'dialogue_evaluation'
    ): void {
        $this->connection->executeStatement(
            'INSERT INTO core_relationship_checkpoint_change '
            . '(token, parent_token, source_character_id, target_kind, target_character_id, source, '
            . 'before_affinity, after_affinity, before_type, after_type) '
            . 'VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)',
            [
                $token, $parent, $pair->source, $pair->targetKind, $pair->targetId, $source,
                $before['affinity'], $after['affinity'], $before['type'], $after['type'],
            ]
        );
    }

    /**
     * Returns the changes recorded with one checkpoint, for the relationship.settled hook (API 2.1).
     *
     * @return list<array{source_character_id: int, target_kind: string, target_character_id: int|null, source: string,
     *     before: array{affinity: int, type: string}, after: array{affinity: int, type: string}}>
     */
    public function changesOf(string $token): array
    {
        $rows = $this->connection->fetchAllAssociative(
            'SELECT source_character_id, target_kind, target_character_id, source, before_affinity, after_affinity, before_type, after_type '
            . 'FROM core_relationship_checkpoint_change WHERE token = ? ORDER BY source_character_id, target_kind, target_character_id',
            [$token]
        );

        return array_map(static fn (array $row): array => [
            'source_character_id' => (int) $row['source_character_id'],
            'target_kind' => (string) $row['target_kind'],
            'target_character_id' => $row['target_character_id'] === null ? null : (int) $row['target_character_id'],
            'source' => (string) $row['source'],
            'before' => ['affinity' => (int) $row['before_affinity'], 'type' => (string) $row['before_type']],
            'after' => ['affinity' => (int) $row['after_affinity'], 'type' => (string) $row['after_type']],
        ], $rows);
    }

    /** Reads a single snapshot of the applied branch, capped at 50 changes plus one to detect truncation. */
    public function currentHistory(): array
    {
        $rows = $this->connection->fetchAllAssociative(<<<'SQL'
            WITH RECURSIVE current_load AS (
                SELECT p.playthrough_id, s.applied_token
                FROM core_playthrough AS p
                JOIN core_relationship_session AS s USING (playthrough_id)
                WHERE p.active
            ), history AS (
                SELECT change.*, 1 AS depth
                FROM current_load AS l
                JOIN core_relationship_checkpoint AS checkpoint
                  ON checkpoint.token = l.applied_token AND checkpoint.playthrough_id = l.playthrough_id
                JOIN core_relationship_checkpoint_change AS change ON change.token = checkpoint.token
                UNION ALL
                SELECT change.*, history.depth + 1
                FROM history
                JOIN core_relationship_checkpoint AS checkpoint ON checkpoint.token = history.parent_token
                JOIN current_load AS l ON l.playthrough_id = checkpoint.playthrough_id
                JOIN core_relationship_checkpoint_change AS change ON change.token = checkpoint.token
                WHERE history.depth < 51
            )
            SELECT l.playthrough_id, l.applied_token, h.parent_token, h.depth,
                   h.source, h.source_character_id, left(actor.canonical_name, 100) AS source_name,
                   h.target_kind, h.target_character_id, left(target.canonical_name, 100) AS target_name,
                   h.before_affinity, h.after_affinity, h.before_type, h.after_type,
                   to_char(checkpoint.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"') AS recorded_at
            FROM current_load AS l
            LEFT JOIN history AS h ON TRUE
            LEFT JOIN core_relationship_checkpoint AS checkpoint ON checkpoint.token = h.token
            LEFT JOIN core_npc AS actor ON actor.character_id = h.source_character_id
            LEFT JOIN core_npc AS target ON target.character_id = h.target_character_id
            ORDER BY h.depth
            SQL);

        $scope = $rows[0] ?? null;
        $result = [
            'playthrough_id' => $scope['playthrough_id'] ?? null,
            'status' => $scope === null ? 'no_active_load' : 'current',
            'history_end' => 'start',
            'items' => [],
        ];
        if ($scope === null || $scope['applied_token'] === null) {
            return $result;
        }

        // Legacy checkpoints contain state without a change or a known parent.
        $last = $rows[array_key_last($rows)];
        if ($last['depth'] === null || $last['parent_token'] !== null) {
            $result['history_end'] = 'earlier_unrecorded';
        }
        if (count($rows) > 50) {
            $result['history_end'] = 'limit';
        }
        if ($scope['depth'] !== null) {
            foreach (array_slice($rows, 0, 50) as $row) {
                unset($row['playthrough_id'], $row['applied_token'], $row['parent_token'], $row['depth']);
                $result['items'][] = $row;
            }
        }

        return $result;
    }

    /**
     * Reads, in one statement and without locks, what the player-attitude view needs for one source NPC.
     *
     * The checkpoint is the one the playthrough's own relationship session has applied, and only
     * while that playthrough is the active one, the same branch Relationship Logs reads. Its state
     * is validated in full or left out; no offer, grant, evidence or change row is selected.
     *
     * @return array{playthrough: bool, source_character: bool, active: bool, checkpoint: ?RelationshipCheckpoint}
     */
    public function playerAttitudeSnapshot(string $playthroughId, int $sourceCharacterId): array
    {
        $row = $this->connection->fetchAssociative(<<<'SQL'
            SELECT EXISTS (SELECT 1 FROM core_playthrough WHERE playthrough_id = :playthrough) AS playthrough_exists,
                   EXISTS (SELECT 1 FROM core_npc WHERE character_id = :source) AS source_exists,
                   COALESCE((SELECT p.active FROM core_playthrough AS p WHERE p.playthrough_id = :playthrough), FALSE) AS active,
                   (SELECT checkpoint.state::text
                      FROM core_playthrough AS p
                      JOIN core_relationship_session AS s USING (playthrough_id)
                      JOIN core_relationship_checkpoint AS checkpoint
                        ON checkpoint.token = s.applied_token AND checkpoint.playthrough_id = p.playthrough_id
                       AND checkpoint.version = 1
                     WHERE p.playthrough_id = :playthrough AND p.active) AS state
            SQL, ['playthrough' => $playthroughId, 'source' => $sourceCharacterId], ['source' => ParameterType::INTEGER]);

        return [
            'playthrough' => self::storedBoolean($row['playthrough_exists'] ?? false),
            'source_character' => self::storedBoolean($row['source_exists'] ?? false),
            'active' => self::storedBoolean($row['active'] ?? false),
            'checkpoint' => is_string($row['state'] ?? null) ? self::decode($row['state']) : null,
        ];
    }

    /** Reads a PostgreSQL boolean without treating the text "f" as true. */
    private static function storedBoolean(mixed $value): bool
    {
        return $value === true || $value === 1 || $value === '1' || $value === 't' || $value === 'true';
    }

    /** Returns only the requested versioned checkpoint. Missing or malformed data never selects another token. */
    public function read(string $playthroughId, string $token): ?RelationshipCheckpoint
    {
        $json = $this->connection->fetchOne(
            'SELECT state FROM core_relationship_checkpoint WHERE token = :token AND playthrough_id = :playthrough AND version = 1',
            ['token' => $token, 'playthrough' => $playthroughId]
        );

        return is_string($json) ? self::decode($json) : null;
    }

    /** Turns stored checkpoint text into its validated state, or null when it cannot be read in full. */
    private static function decode(string $json): ?RelationshipCheckpoint
    {
        try {
            $state = json_decode($json, false, 8, JSON_THROW_ON_ERROR);
            return $state instanceof stdClass ? RelationshipCheckpoint::fromPayload($state) : null;
        } catch (JsonException|InvalidArgumentException) {
            return null;
        }
    }
}
