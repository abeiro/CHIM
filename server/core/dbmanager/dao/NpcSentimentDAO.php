<?php

/**
 * Reads and appends the sentiment snapshots of directed pairs (core_npc_sentiment_snapshot) with DBAL.
 *
 * A snapshot is append-only: the sentiments worker inserts one after each run that read new events for a pair and
 * keeps the newest KEEP rows of the pair. The newest surviving row is the pair's current state; loading an older
 * save removes newer rows through the cursor foreign keys. Phase 1 learns NPC -> player pairs (target_character_id
 * null). NPC -> NPC pairs (target_kind npc) hold the start state SentimentSeeds writes from a bio seed and, with
 * sentiments.npc_learning on, the worker's learned rows (state.learned); every NPC -> player read and write here names
 * the player kind, so it never sees them.
 */
declare(strict_types=1);

namespace Chim\Core\DbManager\Dao;

use Chim\Core\Entities\System\NpcDataKeys;
use Doctrine\DBAL\ArrayParameterType;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\ParameterType;
use Doctrine\ORM\EntityManagerInterface;
use InvalidArgumentException;
use LogicException;

final class NpcSentimentDAO
{
    public const TARGET_PLAYER = 'player';
    public const TARGET_NPC = 'npc';

    // Snapshots kept per pair; older ones only show the history in the UI.
    public const KEEP = 50;

    private const COLUMNS = 'id, playthrough_id, source_character_id, target_kind, target_character_id, cursor_gamets, '
        . 'cursor_gametm, cursor_event_id, cursor_diary_id, state, vector, labels, evaluations, created_at';

    private static ?EntityManagerInterface $entityManager = null;

    /**
     * Connects the DAO to the shared EntityManager.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$entityManager = $entityManager;
    }

    /**
     * Returns the newest snapshot of a pair, or null when the pair has none.
     *
     * @return array<string, mixed>|null
     */
    public static function latest(string $playthroughId, int $sourceId, ?int $targetId = null): ?array
    {
        $row = self::connection()->fetchAssociative(
            'SELECT ' . self::COLUMNS . ' FROM core_npc_sentiment_snapshot WHERE playthrough_id = :playthrough '
            . 'AND source_character_id = :source AND target_kind = :kind AND target_character_id IS NOT DISTINCT FROM CAST(:target AS integer) '
            . 'ORDER BY id DESC LIMIT 1',
            self::pair($playthroughId, $sourceId, $targetId)
        );

        return $row === false ? null : self::decode($row);
    }

    /**
     * Returns up to $limit snapshots of a pair, newest first, without the engine state.
     *
     * @return list<array<string, mixed>>
     */
    public static function history(string $playthroughId, int $sourceId, ?int $targetId, int $limit): array
    {
        $rows = self::connection()->fetchAllAssociative(
            'SELECT ' . self::COLUMNS . ' FROM core_npc_sentiment_snapshot WHERE playthrough_id = :playthrough '
            . 'AND source_character_id = :source AND target_kind = :kind AND target_character_id IS NOT DISTINCT FROM CAST(:target AS integer) '
            . 'ORDER BY id DESC LIMIT ' . max(1, min(self::KEEP, $limit)),
            self::pair($playthroughId, $sourceId, $targetId)
        );

        return array_map(static function (array $row): array {
            $decoded = self::decode($row);
            unset($decoded['state']);

            return $decoded;
        }, $rows);
    }

    /**
     * Returns the NPCs of a playthrough that have a sentiment snapshot toward the player.
     *
     * @return list<int>
     */
    public static function sourcesTowardPlayer(string $playthroughId): array
    {
        return array_map('intval', self::connection()->fetchFirstColumn(
            'SELECT DISTINCT source_character_id FROM core_npc_sentiment_snapshot WHERE playthrough_id = ? AND target_kind = ?',
            [$playthroughId, self::TARGET_PLAYER]
        ));
    }

    /**
     * Returns the newest snapshot of each pair from an NPC toward other NPCs, with the target's name, by target ID.
     *
     * @return list<array<string, mixed>>
     */
    public static function latestTowardNpcs(string $playthroughId, int $sourceId): array
    {
        $rows = self::connection()->fetchAllAssociative(
            'SELECT DISTINCT ON (s.target_character_id) s.' . str_replace(', ', ', s.', self::COLUMNS) . ', n.canonical_name AS target_name '
            . 'FROM core_npc_sentiment_snapshot s JOIN core_npc n ON n.character_id = s.target_character_id '
            . 'WHERE s.playthrough_id = ? AND s.source_character_id = ? AND s.target_kind = ? '
            . 'ORDER BY s.target_character_id, s.id DESC',
            [$playthroughId, $sourceId, self::TARGET_NPC]
        );

        return array_map(static fn (array $row): array => self::decode($row) + ['target_name' => (string) $row['target_name']], $rows);
    }

    /**
     * Returns the NPC -> NPC pairs of a playthrough that the worker has learned (state.learned), as [source, target].
     *
     * @return list<array{0: int, 1: int}>
     */
    public static function learnedNpcPairs(string $playthroughId): array
    {
        $rows = self::connection()->fetchAllAssociative(
            'SELECT DISTINCT source_character_id, target_character_id FROM core_npc_sentiment_snapshot '
            . "WHERE playthrough_id = ? AND target_kind = ? AND state @> '{\"learned\": true}'::jsonb "
            . 'ORDER BY source_character_id, target_character_id',
            [$playthroughId, self::TARGET_NPC]
        );

        return array_map(static fn (array $row): array => [(int) $row['source_character_id'], (int) $row['target_character_id']], $rows);
    }

    /**
     * Returns the full names that name an NPC in a private text: its canonical name and its actors' names, at least
     * three letters long, without the names another NPC also has (compared without case).
     *
     * @return list<string>
     */
    public static function findMatchNames(int $characterId): array
    {
        $names = self::connection()->fetchFirstColumn(
            'WITH named AS (SELECT character_id, btrim(canonical_name) AS name FROM core_npc '
            . 'UNION SELECT character_id, btrim(name) FROM core_npc_actor WHERE name IS NOT NULL) '
            . 'SELECT DISTINCT ON (lower(name)) name FROM named WHERE character_id = :character AND char_length(name) >= 3 '
            . 'AND NOT EXISTS (SELECT 1 FROM named other WHERE other.character_id <> :character AND lower(other.name) = lower(named.name)) '
            . 'ORDER BY lower(name), name',
            ['character' => $characterId]
        );

        return array_values(array_map('strval', $names));
    }

    /**
     * Removes every snapshot of one NPC -> NPC pair; returns how many rows went.
     */
    public static function deleteTowardNpc(string $playthroughId, int $sourceId, int $targetId): int
    {
        return self::connection()->executeStatement(
            'DELETE FROM core_npc_sentiment_snapshot WHERE playthrough_id = :playthrough AND source_character_id = :source '
            . 'AND target_kind = :kind AND target_character_id = :target',
            self::pair($playthroughId, $sourceId, $targetId)
        );
    }

    /**
     * Returns an NPC's stored sentiment seed (core_npc.sentiments) and canonical name, or null when the NPC is missing.
     *
     * @return array{name: string, seed: mixed}|null
     */
    public static function findSeed(int $characterId): ?array
    {
        $row = self::connection()->fetchAssociative('SELECT canonical_name, sentiments FROM core_npc WHERE character_id = ?', [$characterId]);

        return $row === false ? null : ['name' => (string) $row['canonical_name'], 'seed' => $row['sentiments']];
    }

    /**
     * Returns the NPCs whose sentiment seed names a target, compared without case.
     *
     * @return list<int>
     */
    public static function findSeedSourcesNaming(string $name): array
    {
        return array_map('intval', self::connection()->fetchFirstColumn(
            "SELECT character_id FROM core_npc WHERE jsonb_typeof(sentiments->'targets') = 'object' "
            . "AND EXISTS (SELECT 1 FROM jsonb_object_keys(sentiments->'targets') AS target(name) WHERE lower(target.name) = lower(?)) "
            . 'ORDER BY character_id',
            [$name]
        ));
    }

    /**
     * Returns the character IDs of NPCs by canonical name, compared without case: lower-case name => IDs.
     *
     * @param list<string> $names
     * @return array<string, list<int>>
     */
    public static function findCharactersNamed(array $names): array
    {
        if ($names === []) {
            return [];
        }
        $found = [];
        foreach (self::connection()->fetchAllAssociative(
            'SELECT character_id, lower(canonical_name) AS name FROM core_npc WHERE lower(canonical_name) IN (?) ORDER BY character_id',
            [array_values(array_unique(array_map('mb_strtolower', $names)))],
            [ArrayParameterType::STRING]
        ) as $row) {
            $found[(string) $row['name']][] = (int) $row['character_id'];
        }

        return $found;
    }

    /**
     * Appends a snapshot and removes the pair's rows beyond the newest KEEP, in one transaction; returns the new ID.
     *
     * @param array{playthrough_id: string, source_character_id: int, target_character_id?: int|null, cursor_gamets: int,
     *     cursor_gametm: int, cursor_event_id: int|null, cursor_diary_id: int|null, state: array<string, mixed>,
     *     vector: array<string, int>, labels: list<array<string, mixed>>, evaluations: int} $snapshot
     */
    public static function append(array $snapshot): int
    {
        if ($snapshot['cursor_event_id'] === null && $snapshot['cursor_diary_id'] === null) {
            throw new InvalidArgumentException('A sentiment snapshot needs a cursor event or diary.');
        }
        $target = $snapshot['target_character_id'] ?? null;
        $pair = self::pair($snapshot['playthrough_id'], $snapshot['source_character_id'], $target);

        return self::connection()->transactional(static function (Connection $connection) use ($snapshot, $pair): int {
            $json = static fn (array $value, bool $object): string => json_encode(
                $object ? (object) $value : array_values($value),
                JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES
            );
            $id = (int) $connection->fetchOne(
                'INSERT INTO core_npc_sentiment_snapshot (playthrough_id, source_character_id, target_kind, target_character_id, '
                . 'cursor_gamets, cursor_gametm, cursor_event_id, cursor_diary_id, state, vector, labels, evaluations) '
                . 'VALUES (:playthrough, :source, :kind, :target, :gamets, :gametm, :event, :diary, CAST(:state AS jsonb), '
                . 'CAST(:vector AS jsonb), CAST(:labels AS jsonb), :evaluations) RETURNING id',
                $pair + [
                    'gamets' => $snapshot['cursor_gamets'],
                    'gametm' => $snapshot['cursor_gametm'],
                    'event' => $snapshot['cursor_event_id'],
                    'diary' => $snapshot['cursor_diary_id'],
                    'state' => $json($snapshot['state'], true),
                    'vector' => $json($snapshot['vector'], true),
                    'labels' => $json($snapshot['labels'], false),
                    'evaluations' => $snapshot['evaluations'],
                ],
                ['target' => $pair['target'] === null ? ParameterType::NULL : ParameterType::INTEGER]
            );
            $connection->executeStatement(
                'DELETE FROM core_npc_sentiment_snapshot WHERE playthrough_id = :playthrough AND source_character_id = :source '
                . 'AND target_kind = :kind AND target_character_id IS NOT DISTINCT FROM CAST(:target AS integer) AND id NOT IN ('
                . 'SELECT id FROM core_npc_sentiment_snapshot WHERE playthrough_id = :playthrough AND source_character_id = :source '
                . 'AND target_kind = :kind AND target_character_id IS NOT DISTINCT FROM CAST(:target AS integer) ORDER BY id DESC LIMIT '
                . self::KEEP . ')',
                $pair
            );

            return $id;
        });
    }

    /**
     * Removes every snapshot of the snapshot's pair and stores it as the only one, in one transaction; the
     * recalculation script uses it to replace a pair's learned history.
     *
     * @param array<string, mixed> $snapshot As for append().
     */
    public static function replace(array $snapshot): int
    {
        $pair = self::pair($snapshot['playthrough_id'], $snapshot['source_character_id'], $snapshot['target_character_id'] ?? null);

        return self::connection()->transactional(static function (Connection $connection) use ($snapshot, $pair): int {
            $connection->executeStatement(
                'DELETE FROM core_npc_sentiment_snapshot WHERE playthrough_id = :playthrough AND source_character_id = :source '
                . 'AND target_kind = :kind AND target_character_id IS NOT DISTINCT FROM CAST(:target AS integer)',
                $pair
            );

            return self::append($snapshot);
        });
    }

    /**
     * Returns the bound parameters that name a pair.
     *
     * @return array{playthrough: string, source: int, kind: string, target: int|null}
     */
    private static function pair(string $playthroughId, int $sourceId, ?int $targetId): array
    {
        if ($targetId !== null && ($targetId <= 0 || $targetId === $sourceId)) {
            throw new InvalidArgumentException('A sentiment target NPC must be another NPC.');
        }

        return [
            'playthrough' => $playthroughId,
            'source' => $sourceId,
            'kind' => $targetId === null ? self::TARGET_PLAYER : self::TARGET_NPC,
            'target' => $targetId,
        ];
    }

    /**
     * Decodes a stored row: integers as integers and the JSON columns as arrays.
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>
     */
    private static function decode(array $row): array
    {
        $json = static fn (mixed $value): array => is_array($decoded = json_decode((string) $value, true)) ? $decoded : [];
        $int = static fn (mixed $value): ?int => $value === null ? null : (int) $value;

        return [
            'id' => (int) $row['id'],
            'playthrough_id' => (string) $row['playthrough_id'],
            'source_character_id' => (int) $row['source_character_id'],
            'target_kind' => (string) $row['target_kind'],
            'target_character_id' => $int($row['target_character_id']),
            'cursor_gamets' => (int) $row['cursor_gamets'],
            'cursor_gametm' => (int) $row['cursor_gametm'],
            'cursor_event_id' => $int($row['cursor_event_id']),
            'cursor_diary_id' => $int($row['cursor_diary_id']),
            'state' => $json($row['state']),
            'vector' => array_map('intval', $json($row['vector'])),
            'labels' => array_values($json($row['labels'])),
            'evaluations' => (int) $row['evaluations'],
            'created_at' => (string) $row['created_at'],
        ];
    }

    /**
     * Returns the DBAL connection of the shared EntityManager.
     */
    /**
     * Replaces an NPC's game relationships, extended_data.relationships {entries: [...]} (SentimentGameRelationships).
     *
     * @param list<array<string, mixed>> $entries
     */
    public static function storeGameRelationships(int $characterId, array $entries): void
    {
        self::connection()->executeStatement(
            "UPDATE core_npc SET extended_data = jsonb_set(CASE WHEN jsonb_typeof(extended_data) = 'object' THEN extended_data ELSE '{}'::jsonb END, "
            . "'{" . NpcDataKeys::EXTENDED_RELATIONSHIPS . "}', CAST(:entries AS jsonb)) WHERE character_id = :id",
            ['entries' => json_encode(['entries' => $entries], JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE), 'id' => $characterId]
        );
    }

    /**
     * The game relationships of some NPCs and their base records: character_id, entries (JSON text or null) and bases
     * (JSON text of [{plugin, formid}] or null).
     *
     * @param list<int> $characterIds
     * @return list<array<string, mixed>>
     */
    public static function findGameRelationships(array $characterIds): array
    {
        return self::connection()->fetchAllAssociative(
            "SELECT n.character_id, n.extended_data -> '" . NpcDataKeys::EXTENDED_RELATIONSHIPS . "' -> 'entries' AS entries, "
            . "(SELECT json_agg(json_build_object('plugin', a.base_plugin, 'formid', a.base_formid)) FROM core_npc_actor a "
            . 'WHERE a.character_id = n.character_id AND a.base_plugin IS NOT NULL AND a.base_formid IS NOT NULL) AS bases '
            . 'FROM core_npc n WHERE n.character_id IN (?)',
            [$characterIds],
            [ArrayParameterType::INTEGER]
        );
    }

    private static function connection(): Connection
    {
        return (self::$entityManager ?? throw new LogicException('Database::boot() must be called before sentiment snapshots are used.'))
            ->getConnection();
    }
}
