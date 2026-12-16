<?php

/**
 * Reads and writes supplied item descriptions (core_item_description), and reads one together with its authored override.
 *
 * Besides the catalog import, the rows of a key no catalog covers can come
 * from the game's own text or from a picture of the item (see
 * ItemDescription::GAME_TEXT_VERSION and PICTURE_VERSION). They never
 * replace a row that has text.
 *
 * Plain SQL through DBAL is used, so an import never flushes other pending
 * entity changes. The prompt reads the supplied and the authored row of one
 * key in a single statement, by primary key, so it never mixes two states.
 */
declare(strict_types=1);

namespace Chim\Core\DbManager\Dao;

use DateTimeImmutable;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\Platforms\PostgreSQLPlatform;
use Doctrine\ORM\EntityManagerInterface;
use LogicException;

final class ItemDescriptionDAO
{
    private const TIME_FORMAT = 'Y-m-d H:i:s.uP';

    // The package columns, in the order the import writes them.
    private const ROW_COLUMNS = ['reported_plugin', 'name', 'description', 'row_sha256'];

    private static ?self $instance = null;

    /**
     * Creates a DAO connected to the shared EntityManager.
     */
    private function __construct(private readonly EntityManagerInterface $entityManager)
    {
    }

    /**
     * Configures the shared DAO instance.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$instance = new self($entityManager);
    }

    /**
     * Runs the work in one transaction that no other catalog import can enter at the same time.
     *
     * On PostgreSQL the supplied table is locked against other writers (reads
     * go on); the lock is released when the transaction ends.
     */
    public static function inImportTransaction(callable $work): mixed
    {
        $connection = self::getInstance()->connection();

        return $connection->transactional(static function (Connection $connection) use ($work): mixed {
            if ($connection->getDatabasePlatform() instanceof PostgreSQLPlatform) {
                $connection->executeStatement('LOCK TABLE public.core_item_description IN SHARE ROW EXCLUSIVE MODE');
            }

            return $work();
        });
    }

    /**
     * Returns the checksum of every stored row, by "plugin|baseid".
     *
     * @return array<string, string>
     */
    public static function checksums(): array
    {
        $checksums = [];
        foreach (self::getInstance()->connection()->fetchAllAssociative('SELECT plugin, baseid, row_sha256 FROM core_item_description') as $row) {
            $checksums[$row['plugin'] . '|' . $row['baseid']] = (string) $row['row_sha256'];
        }

        return $checksums;
    }

    /**
     * Writes package rows: new keys are inserted, changed ones rewritten, unchanged ones left alone.
     *
     * Keys missing from the package are kept. Called inside inImportTransaction(),
     * with the checksums read in the same transaction.
     *
     * @param list<array{plugin: string, baseid: string, reported_plugin: string, name: string, description: string, row_sha256: string}> $rows
     * @param array<string, string> $storedChecksums "plugin|baseid" => row_sha256 already stored.
     * @return array{inserted: int, updated: int, unchanged: int}
     */
    public static function saveRows(array $rows, array $storedChecksums, string $catalogVersion, DateTimeImmutable $now): array
    {
        $connection = self::getInstance()->connection();
        $counts = ['inserted' => 0, 'updated' => 0, 'unchanged' => 0];
        $assignments = implode(', ', array_map(static fn (string $column): string => "{$column} = :{$column}", self::ROW_COLUMNS));
        $updateSql = "UPDATE core_item_description SET {$assignments}, catalog_version = :version, updated_at = :now "
            . 'WHERE plugin = :plugin AND baseid = :baseid';
        $insertSql = 'INSERT INTO core_item_description (plugin, baseid, ' . implode(', ', self::ROW_COLUMNS) . ', catalog_version, created_at, updated_at) '
            . 'VALUES (:plugin, :baseid, :' . implode(', :', self::ROW_COLUMNS) . ', :version, :now, :now)';

        foreach ($rows as $row) {
            $stored = $storedChecksums[$row['plugin'] . '|' . $row['baseid']] ?? null;
            if ($stored === $row['row_sha256']) {
                $counts['unchanged']++;
                continue;
            }
            $parameters = [
                'plugin' => $row['plugin'],
                'baseid' => $row['baseid'],
                'version' => $catalogVersion,
                'now' => $now->format(self::TIME_FORMAT),
            ];
            foreach (self::ROW_COLUMNS as $column) {
                $parameters[$column] = $row[$column];
            }
            $connection->executeStatement($stored === null ? $insertSql : $updateSql, $parameters);
            $counts[$stored === null ? 'inserted' : 'updated']++;
        }

        return $counts;
    }

    /**
     * Returns the number of stored rows and the catalog versions that wrote them, for the status command.
     *
     * @return array{rows: int, catalog_versions: array<string, int>}
     */
    public static function summary(): array
    {
        $versions = [];
        $rows = self::getInstance()->connection()->fetchAllAssociative(
            'SELECT catalog_version, COUNT(*) AS row_count FROM core_item_description GROUP BY catalog_version ORDER BY catalog_version'
        );
        foreach ($rows as $row) {
            $versions[(string) $row['catalog_version']] = (int) $row['row_count'];
        }

        return ['rows' => array_sum($versions), 'catalog_versions' => $versions];
    }

    /**
     * Returns the supplied and the authored description of one exact key, read in one statement.
     *
     * Each value is null when that row does not exist; the authored one is
     * also null when its row has no description.
     *
     * @return array{factory: ?string, custom: ?string}
     */
    public static function findForPrompt(string $plugin, string $baseid): array
    {
        $row = self::getInstance()->connection()->fetchAssociative(
            'SELECT f.description AS factory, c.description AS custom FROM (SELECT 1 AS one) k '
            . 'LEFT JOIN core_item_description f ON f.plugin = :plugin AND f.baseid = :baseid '
            . 'LEFT JOIN core_item_description_custom c ON c.plugin = :plugin AND c.baseid = :baseid',
            ['plugin' => $plugin, 'baseid' => $baseid]
        );

        return [
            'factory' => is_array($row) && $row['factory'] !== null ? (string) $row['factory'] : null,
            'custom' => is_array($row) && $row['custom'] !== null ? (string) $row['custom'] : null,
        ];
    }

    /** Send only installed keys to the game. Report authored rows excluded before native lookup. */
    public static function creatorCandidates(Connection $db, ?array &$skips = null): array
    {
        $rows = $db->fetchAllAssociative(<<<'SQL'
            WITH described AS (
                SELECT plugin, baseid, 0 AS priority FROM core_item_description_custom
                UNION ALL
                SELECT plugin, baseid, 1 FROM core_item_description WHERE description <> ''
            ), checked AS (
                SELECT d.plugin, d.baseid, min(d.priority) AS priority,
                    CASE
                        WHEN d.baseid = '00000000' THEN 'Invalid local ID'
                        WHEN d.plugin !~ '^[^/\\:*?"<>|[:cntrl:]]{1,124}\.es[mpl]$' THEN 'Invalid plugin filename'
                        WHEN g.formid_prefix IS NULL THEN 'Plugin not loaded'
                        WHEN g.is_light AND left(d.baseid, 5) <> '00000' THEN 'Local ID exceeds light plugin range'
                        WHEN EXISTS (SELECT 1 FROM core_game_files other WHERE other.formid_prefix = g.formid_prefix
                            AND other.is_light = g.is_light AND other.canonical_name <> d.plugin)
                            THEN 'Ambiguous load order'
                    END AS reason
                FROM described d LEFT JOIN core_game_files g ON g.canonical_name = d.plugin
                WHERE d.plugin NOT IN ('skyrim.esm', 'chim.esp') AND (d.priority = 0 OR g.formid_prefix IS NOT NULL)
                GROUP BY d.plugin, d.baseid, g.formid_prefix, g.is_light
            ), ranked AS (
                SELECT *, row_number() OVER by_status AS position, count(*) OVER (PARTITION BY reason IS NULL) AS total
                FROM checked WHERE reason IS NULL OR priority = 0
                WINDOW by_status AS (PARTITION BY reason IS NULL ORDER BY priority, plugin, baseid)
            )
            SELECT plugin || ':' || right(baseid, 6) AS id, reason, total FROM ranked
            WHERE position <= CASE WHEN reason IS NULL THEN 8193 ELSE 32 END
            ORDER BY position
            SQL);
        $keys = [];
        $skips = ['count' => 0, 'examples' => []];
        foreach ($rows as $row) {
            if ($row['reason'] === null) {
                $keys[] = $row['id'];
            } else {
                $skips['count'] = (int) $row['total'];
                $skips['examples'][$row['id']] = $row['reason'];
            }
        }
        return $keys;
    }

    /** Overlay authored labels and tags only on keys already allowed by the creator. */
    public static function creatorOverrides(Connection $db, array $ids): array
    {
        return $db->fetchAllAssociative(<<<'SQL'
            SELECT id, c.name, c.tags
            FROM jsonb_array_elements_text(?::jsonb) AS k(id)
            JOIN core_item_description_custom c
                ON c.plugin = CASE WHEN strpos(id, ':') > 0 THEN split_part(id, ':', 1) ELSE 'skyrim.esm' END
                AND c.baseid = '00' || right(id, 6)
            WHERE c.tags <> '' OR trim(c.name) <> ''
            SQL, [json_encode(array_values($ids), JSON_THROW_ON_ERROR)]);
    }

    /** Match a search phrase or draft keywords against the effective text, including authored overrides. */
    public static function creatorMatches(Connection $db, array $ids, array $terms, bool $words): array
    {
        if (!$terms || !$ids) {
            return [];
        }
        $sql = <<<'SQL'
            WITH wanted AS (
                SELECT id, CASE WHEN strpos(id, ':') > 0 THEN split_part(id, ':', 1) ELSE 'skyrim.esm' END AS plugin,
                    '00' || right(id, 6) AS baseid
                FROM jsonb_array_elements_text(?::jsonb) AS k(id)
            ), effective AS (
                SELECT id, CASE WHEN c.description ~ '[^[:space:]]' THEN c.description ELSE f.description END AS description
                FROM wanted w LEFT JOIN core_item_description f USING (plugin,baseid)
                    LEFT JOIN core_item_description_custom c USING (plugin,baseid)
            )
            SQL;
        $keys = json_encode(array_values($ids), JSON_THROW_ON_ERROR);
        if (!$words) {
            return $db->fetchAllKeyValue($sql . ' SELECT id, 1 FROM effective WHERE strpos(lower(description), lower(?)) > 0',
                [$keys, $terms[0]]);
        }
        // Count distinct terms, never repeated words. Only the final shortlist needs actual excerpts.
        return $db->fetchAllKeyValue($sql . <<<'SQL'

            , terms AS (SELECT jsonb_array_elements_text(?::jsonb) AS word)
            SELECT id, count(DISTINCT word) FROM effective
                CROSS JOIN LATERAL regexp_split_to_table(lower(left(description, 2048)), '[^[:alnum:]]+') AS tokens(word)
                JOIN terms USING (word)
            GROUP BY id
            SQL, [$keys, json_encode(array_values($terms), JSON_THROW_ON_ERROR)]);
    }

    /**
     * Read one bounded creator selection by resolved plugin and local ID, independent of load order.
     * @param list<array{string, string, string}> $keys Creator key, canonical plugin and local base ID.
     */
    public static function findForCreator(array $keys): array
    {
        if (!$keys) {
            return [];
        }
        $values = implode(', ', array_fill(0, count($keys), '(?, ?, ?)'));
        return self::getInstance()->connection()->fetchAllAssociative(
            "WITH wanted(id, plugin, baseid) AS (VALUES {$values}) "
            . 'SELECT w.id, f.description AS factory, c.description AS custom FROM wanted w '
            . 'LEFT JOIN core_item_description f ON f.plugin = w.plugin AND f.baseid = w.baseid '
            . 'LEFT JOIN core_item_description_custom c ON c.plugin = w.plugin AND c.baseid = w.baseid',
            array_merge(...$keys)
        );
    }

    /**
     * Verifies the reported owners and reads the nearby sample's exact catalog keys in one statement.
     * An inactive or ambiguous prefix never contributes a row, even when its catalog entry exists.
     *
     * @param list<array{string, int, string, string}> $keys Prefix, light flag, canonical plugin and local base ID.
     */
    public static function findNearbyForPrompt(array $keys): array {
        if ($keys === []) {
            return [];
        }
        $values = implode(', ', array_fill(0, count($keys), '(?, CAST(? AS BOOLEAN), ?, ?)'));
        return self::getInstance()->connection()->fetchAllAssociative(
            "WITH wanted(prefix, is_light, plugin, baseid) AS (VALUES {$values}) "
            . 'SELECT w.prefix, w.plugin, w.baseid, f.description AS factory, c.description AS custom FROM wanted w '
            . 'JOIN core_game_files p ON p.canonical_name = w.plugin AND p.formid_prefix = w.prefix AND p.is_light = w.is_light '
            . 'LEFT JOIN core_item_description f ON f.plugin = w.plugin AND f.baseid = w.baseid '
            . 'LEFT JOIN core_item_description_custom c ON c.plugin = w.plugin AND c.baseid = w.baseid '
            . 'WHERE NOT EXISTS (SELECT 1 FROM core_game_files other WHERE other.formid_prefix = w.prefix '
            . 'AND other.is_light = w.is_light AND other.canonical_name <> w.plugin)',
            array_merge(...$keys)
        );
    }

    /**
     * Stores the game's own text for a key that has no row yet, or replaces a blank picture claim of it.
     *
     * Written rows carry catalog_version $gameVersion. Any row with text,
     * from the catalog, the game or a picture, is never touched, so the first
     * text kept for a key stays until a catalog import or an author replaces it.
     */
    public static function saveGameText(array $row, string $pictureVersion, string $gameVersion, DateTimeImmutable $now): bool
    {
        return self::getInstance()->connection()->executeStatement(
            'INSERT INTO core_item_description (plugin, baseid, reported_plugin, name, description, row_sha256, catalog_version, created_at, updated_at) '
            . 'VALUES (:plugin, :baseid, :reported_plugin, :name, :description, :row_sha256, :game, :now, :now) '
            . 'ON CONFLICT (plugin, baseid) DO UPDATE SET reported_plugin = EXCLUDED.reported_plugin, name = EXCLUDED.name, '
            . 'description = EXCLUDED.description, row_sha256 = EXCLUDED.row_sha256, catalog_version = EXCLUDED.catalog_version, '
            . 'created_at = EXCLUDED.created_at, updated_at = EXCLUDED.updated_at '
            . "WHERE core_item_description.description = '' AND core_item_description.catalog_version = :picture",
            $row + ['game' => $gameVersion, 'picture' => $pictureVersion, 'now' => $now->format(self::TIME_FORMAT)]
        ) > 0;
    }

    /**
     * Returns what ItemVision needs to know about one key: the authored text, and the supplied text with its version.
     *
     * unspent is true for a supplied row whose updated_at still equals its
     * created_at, which for a picture claim means its picture has not arrived.
     *
     * @return array{custom: ?string, description: ?string, version: ?string, unspent: bool}
     */
    public static function findForVision(string $plugin, string $baseid): array
    {
        $row = self::getInstance()->connection()->fetchAssociative(
            'SELECT c.description AS custom, f.description, f.catalog_version AS version, '
            . 'COALESCE(f.updated_at = f.created_at, FALSE) AS unspent FROM (SELECT 1 AS one) k '
            . 'LEFT JOIN core_item_description f ON f.plugin = :plugin AND f.baseid = :baseid '
            . 'LEFT JOIN core_item_description_custom c ON c.plugin = :plugin AND c.baseid = :baseid',
            ['plugin' => $plugin, 'baseid' => $baseid]
        );

        return [
            'custom' => is_array($row) && $row['custom'] !== null ? (string) $row['custom'] : null,
            'description' => is_array($row) && $row['description'] !== null ? (string) $row['description'] : null,
            'version' => is_array($row) && $row['version'] !== null ? (string) $row['version'] : null,
            'unspent' => is_array($row) && in_array($row['unspent'], [true, 1, 't'], true),
        ];
    }

    /**
     * Claims a key for one picture description.
     *
     * Claimable are a key with no row (a blank claim row is written), a row
     * holding only the game's text (it becomes a claim that keeps the text, so
     * readers still show it), and a claim older than $retryBefore that is blank
     * or whose picture never arrived. The claim is the attempt: created_at and
     * updated_at are both set to its time, so countWrittenSince() counts it once
     * whether or not a picture ever arrives. False for any other row: catalog
     * text, a finished picture, or a newer claim.
     */
    public static function claimForPicture(array $row, string $pictureVersion, string $gameVersion, DateTimeImmutable $now, DateTimeImmutable $retryBefore): bool
    {
        return self::getInstance()->connection()->executeStatement(
            'INSERT INTO core_item_description (plugin, baseid, reported_plugin, name, description, row_sha256, catalog_version, created_at, updated_at) '
            . "VALUES (:plugin, :baseid, :reported_plugin, :name, '', :row_sha256, :picture, :now, :now) "
            . 'ON CONFLICT (plugin, baseid) DO UPDATE SET reported_plugin = EXCLUDED.reported_plugin, name = EXCLUDED.name, '
            . "row_sha256 = CASE WHEN core_item_description.description = '' THEN EXCLUDED.row_sha256 ELSE core_item_description.row_sha256 END, "
            . 'catalog_version = EXCLUDED.catalog_version, created_at = EXCLUDED.created_at, updated_at = EXCLUDED.updated_at '
            . "WHERE (core_item_description.catalog_version = :game AND core_item_description.description <> '') "
            . 'OR (core_item_description.catalog_version = :picture AND core_item_description.updated_at < :retry_before '
            . "AND (core_item_description.description = '' OR core_item_description.updated_at = core_item_description.created_at))",
            $row + ['picture' => $pictureVersion, 'game' => $gameVersion, 'now' => $now->format(self::TIME_FORMAT),
                'retry_before' => $retryBefore->format(self::TIME_FORMAT)]
        ) > 0;
    }

    /**
     * Spends a fresh claim once, when its picture arrives, and returns the item's name, plugin and the text the claim holds.
     *
     * The text is blank, or the game's own text the claim kept. An unspent
     * claim has updated_at equal to created_at; spending moves updated_at on, so
     * a second picture for the same claim gets null and is never queued. A claim
     * made before $claimedAfter has expired.
     *
     * @return array{name: string, reported_plugin: string, description: string}|null
     */
    public static function spendPictureClaim(string $plugin, string $baseid, string $pictureVersion, DateTimeImmutable $now, DateTimeImmutable $claimedAfter): ?array
    {
        $claim = self::getInstance()->connection()->fetchAssociative(
            // Always later than the claim, even when the clock did not move or went back.
            "UPDATE core_item_description SET updated_at = GREATEST(CAST(:now AS TIMESTAMPTZ), created_at + INTERVAL '1 microsecond') "
            . 'WHERE plugin = :plugin AND baseid = :baseid AND catalog_version = :picture '
            . 'AND updated_at = created_at AND created_at > :claimed_after RETURNING name, reported_plugin, description',
            ['plugin' => $plugin, 'baseid' => $baseid, 'picture' => $pictureVersion, 'now' => $now->format(self::TIME_FORMAT),
                'claimed_after' => $claimedAfter->format(self::TIME_FORMAT)]
        );

        return is_array($claim)
            ? ['name' => (string) $claim['name'], 'reported_plugin' => (string) $claim['reported_plugin'], 'description' => (string) $claim['description']]
            : null;
    }

    /**
     * Writes the text a picture gave into its claim while the claim still holds $before; false when it changed meanwhile.
     */
    public static function savePictureText(string $plugin, string $baseid, string $description, string $rowSha256, string $before, string $pictureVersion, DateTimeImmutable $now): bool
    {
        return self::getInstance()->connection()->executeStatement(
            'UPDATE core_item_description SET description = :description, row_sha256 = :row_sha256, updated_at = :now '
            . 'WHERE plugin = :plugin AND baseid = :baseid AND description = :before AND catalog_version = :picture',
            ['plugin' => $plugin, 'baseid' => $baseid, 'description' => $description, 'row_sha256' => $rowSha256, 'before' => $before,
                'picture' => $pictureVersion, 'now' => $now->format(self::TIME_FORMAT)]
        ) > 0;
    }

    /**
     * Counts the rows of one generated catalog version written or claimed since $since, for the hourly limits.
     */
    public static function countWrittenSince(string $catalogVersion, DateTimeImmutable $since): int
    {
        return (int) self::getInstance()->connection()->fetchOne(
            'SELECT COUNT(*) FROM core_item_description WHERE catalog_version = :version AND created_at >= :since',
            ['version' => $catalogVersion, 'since' => $since->format(self::TIME_FORMAT)]
        );
    }

    /**
     * Returns the database connection behind the shared EntityManager.
     */
    private function connection(): Connection
    {
        return $this->entityManager->getConnection();
    }

    /**
     * Returns the configured DAO.
     */
    private static function getInstance(): self
    {
        return self::$instance ?? throw new LogicException(
            'Database::boot() must be called before reading or writing item descriptions.'
        );
    }
}
