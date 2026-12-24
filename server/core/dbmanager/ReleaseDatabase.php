<?php

/** Check release history and install CHIM's shipped content on the migration connection. */
declare(strict_types=1);

namespace Chim\Core\DbManager;

use Chim\Core\DbManager\Dao\OghmaArticleDAO;
use Chim\Core\Entities\System\NpcBiographyCatalog;
use Chim\Core\Entities\System\OghmaCatalogState;
use Chim\Managers\ActionsManager\ActionBase;
use Chim\Managers\OghmaManager\OghmaImporter;
use Chim\Managers\WorldManager\ItemDescriptionImporter;
use DateTimeImmutable;
use Doctrine\DBAL\Connection;
use Doctrine\Migrations\Configuration\Connection\ExistingConnection;
use Doctrine\Migrations\Configuration\Migration\ConfigurationArray;
use Doctrine\Migrations\DependencyFactory;
use Doctrine\Migrations\MigratorConfiguration;
use RuntimeException;

final class ReleaseDatabase
{
    // Databases that ran 6 before 4 and 5 were merged may still run them: neither touches what 6 changes.
    private const LATE = ['Chim\\Migrations\\Version00000000000004', 'Chim\\Migrations\\Version00000000000005'];
    private const LATE_AFTER = 'Chim\\Migrations\\Version00000000000006';

    /** The same ordered migration names identify releases in backups and running databases. */
    public static function versions(): array
    {
        $versions = [];
        foreach (glob(__DIR__ . '/migrations/Version*.php') ?: [] as $file) {
            $name = basename($file, '.php');
            if (!preg_match('/^Version[0-9]{14}$/D', $name)) {
                throw new RuntimeException("Invalid CHIM migration name: {$name}");
            }
            $versions[] = 'Chim\\Migrations\\' . $name;
        }
        sort($versions, SORT_STRING);
        if (($versions[0] ?? '') !== 'Chim\\Migrations\\Version00000000000001') {
            throw new RuntimeException('The CHIM release baseline is missing.');
        }

        return $versions;
    }

    /** Only an empty install or an uninterrupted prefix of the released migrations may advance. */
    public static function checkHistory(Connection $connection, bool $complete = false): void
    {
        $versions = self::versions();
        $tables = $connection->fetchAssociative("SELECT
            to_regclass(format('%I.doctrine_migration_versions', current_schema())) AS history,
            to_regclass(format('%I.core_npc_biography_catalog_state', current_schema())) AS biographies");
        $applied = $tables['history'] === null
            ? [] : $connection->fetchFirstColumn('SELECT version FROM doctrine_migration_versions ORDER BY version COLLATE "C"');
        $late = in_array(self::LATE_AFTER, $applied, true) ? array_diff(self::LATE, $applied) : [];
        $expected = array_values(array_diff(array_slice($versions, 0, count($applied) + count($late)), $late));
        // The pre-release schema used the same first version before the biography package was finalized.
        if ($applied !== $expected || ($applied !== [] && $tables['biographies'] === null)) {
            throw new RuntimeException('Unsupported CHIM database history. Use the matching release or a new empty database. Development databases cannot be upgraded.');
        }
        if ($complete && $applied !== $versions) {
            throw new RuntimeException('CHIM database setup is pending. Stop writers and run php bin/migrate.php.');
        }
    }

    /**
     * Whether a backup that applied $count migrations, the last being $last, comes from a supported history: an
     * uninterrupted prefix, or one still missing the late migrations (see checkHistory()).
     */
    public static function supportsBackup(int $count, string $last): bool
    {
        $position = array_search($last, self::versions(), true);
        if ($position === false) {
            return false;
        }
        $missing = $position + 1 - $count;

        return $missing === 0 || ($missing > 0 && $missing <= count(self::LATE) && strcmp($last, self::LATE_AFTER) >= 0);
    }

    /** Status checks and installations must discover the same migrations on the same connection. */
    public static function factory(Connection $connection): DependencyFactory
    {
        return DependencyFactory::fromConnection(
            new ConfigurationArray(require __DIR__ . '/migrations.php'),
            new ExistingConnection($connection)
        );
    }

    /** Apply the missing suffix in the caller's transaction. Return the newly installed class names. */
    public static function migrateSchema(Connection $connection): array
    {
        if (!$connection->isTransactionActive()) {
            throw new RuntimeException('Database updates require a transaction.');
        }
        self::checkHistory($connection);
        $factory = self::factory($connection);
        $factory->getMetadataStorage()->ensureInitialized();
        $pending = $factory->getMigrationStatusCalculator()->getNewMigrations()->getItems();
        if ($pending !== []) {
            $latest = $factory->getVersionAliasResolver()->resolveVersionAlias('latest');
            $plan = $factory->getMigrationPlanCalculator()->getPlanUntilVersion($latest);
            $factory->getMigrator()->migrate($plan, (new MigratorConfiguration())->setAllOrNothing(true));
        }
        self::checkHistory($connection, true);

        return array_map(static fn ($migration): string => (string) $migration->getVersion(), $pending);
    }

    /** Run on every explicit install, update and restore, including releases with content-only changes. */
    public static function syncContent(Connection $connection): void
    {
        ActionBase::sync($connection);
        NpcBiographyCatalog::sync($connection);
        $now = new DateTimeImmutable();
        ItemDescriptionImporter::importCatalog(ItemDescriptionImporter::BUNDLED_PACKAGE, false, $now);
        $bundled = OghmaImporter::loadBundled();
        $status = OghmaCatalogState::status();
        $checksums = OghmaArticleDAO::checksums();
        foreach (['primary' => $bundled['primary']] + $bundled['supplements'] as $name => $package) {
            $current = $name === 'primary' ? $status : ($status['supplements'][$name] ?? []);
            if (($current['manifest_sha256'] ?? null) !== $package['manifest_sha256']
                || array_diff_assoc(array_column($package['rows'], 'row_sha256', 'topic'), $checksums) !== []) {
                OghmaCatalogState::importCatalog($package, $now, $name === 'primary' ? null : $name);
            }
        }
        self::verify($connection);
    }

    /** Check release prerequisites before starting writers or reporting the server ready. */
    public static function verify(Connection $connection): void
    {
        OghmaCatalogState::requireImported();
        NpcBiographyCatalog::requireInstalled($connection, true);
        if (!$connection->fetchOne("SELECT EXISTS (SELECT FROM core_profiles WHERE id = 1 AND settings_role = 'npc_defaults')
            AND EXISTS (SELECT FROM core_timeline_control WHERE control_id = 1)
            AND EXISTS (SELECT FROM core_chat_mode WHERE mode_key = 'standard' AND is_standard)
            AND to_regclass('core_profile_chat_mode') IS NOT NULL
            AND EXISTS (SELECT FROM core_action)
            AND EXISTS (SELECT FROM core_oghma_article) AND EXISTS (SELECT FROM core_item_description)
            AND to_regclass('core_memory_fts_idx') IS NOT NULL AND to_regclass('core_action_combined') IS NOT NULL
            AND to_regprocedure('core_timeline_archive_row()') IS NOT NULL
            AND EXISTS (SELECT FROM pg_trigger WHERE tgrelid = 'core_npc'::regclass AND tgname = 'core_npc_plugins_data_guard')
            AND EXISTS (SELECT FROM pg_class WHERE oid = 'core_oghma_custom'::regclass AND relrowsecurity)")) {
            throw new RuntimeException('CHIM database objects or required defaults are missing. Restore a verified backup.');
        }
    }
}
