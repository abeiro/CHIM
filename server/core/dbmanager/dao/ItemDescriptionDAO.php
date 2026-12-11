<?php

/**
 * Reads and writes supplied item descriptions (core_item_description), and reads one together with its authored override.
 *
 * Plain SQL through DBAL is used, so an import never flushes other pending
 * entity changes. The prompt reads the supplied and the authored row of one
 * key in a single statement, by primary key, so it never mixes two states.
 */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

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
