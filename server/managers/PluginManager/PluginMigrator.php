<?php

/**
 * Runs the SQL files in a plugin's migrations/ folder, which create and change its own database objects.
 *
 * Files are named "0001_create_talks.sql" and run once each, in name order,
 * when the plugin is installed or upgraded; core_plugin_migrations
 * remembers which ran. An optional "0001_create_talks.down.sql" undoes one,
 * and a full uninstall runs those in reverse order. Each file runs in its
 * own transaction.
 *
 * Since plugin API 1.5 a file may hold any SQL: functions, triggers,
 * views and other schemas included. Only the file names are checked.
 * Plugins run with full trust anyway. Tables named with the plugin's
 * prefix (plugin_<id>_) are the ones "Delete data" finds and drops; anything
 * else a plugin creates is removed by its own .down.sql files or
 * uninstall() step.
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager;

use Chevo\Core\DbManager\Database;
use Chevo\Core\Entities\System\PluginData;
use Chevo\Managers\PluginManager\Api\PluginApi;
use DateTimeImmutable;
use DateTimeZone;
use RuntimeException;
use Throwable;

final class PluginMigrator
{
    public const FOLDER = 'migrations';

    private const FILE_PATTERN = '/^(\d{4}_[a-z0-9_]+)\.sql$/';
    private const DOWN_SUFFIX = '.down.sql';

    /**
     * Lists the migration files of a plugin folder, in running order.
     *
     * @return array<string, array{up: string, down: string|null}> Migration name => file paths.
     */
    public static function files(string $directory): array
    {
        $files = [];
        foreach (glob(rtrim($directory, '/\\') . '/' . self::FOLDER . '/*.sql') ?: [] as $path) {
            if (str_ends_with($path, self::DOWN_SUFFIX) || preg_match(self::FILE_PATTERN, basename($path), $match) !== 1) {
                continue;
            }
            $down = substr($path, 0, -4) . self::DOWN_SUFFIX;
            $files[$match[1]] = ['up' => $path, 'down' => is_file($down) ? $down : null];
        }
        ksort($files);

        return $files;
    }

    /**
     * Checks the migration file names of a folder and returns the problems found, for ManifestReader.
     *
     * @return list<string>
     */
    public static function problemsIn(string $directory): array
    {
        $problems = [];
        foreach (glob(rtrim($directory, '/\\') . '/' . self::FOLDER . '/*') ?: [] as $path) {
            $name = basename($path);
            $upName = str_ends_with($name, self::DOWN_SUFFIX) ? substr($name, 0, -strlen(self::DOWN_SUFFIX)) . '.sql' : $name;
            if (preg_match(self::FILE_PATTERN, $upName) !== 1) {
                $problems[] = "Migration file \"{$name}\" must be named like \"0001_create_notes.sql\" or \"0001_create_notes.down.sql\".";
            }
        }

        return $problems;
    }

    /**
     * Runs the migration files not run yet and returns their names.
     *
     * @return list<string>
     * @throws RuntimeException When a file fails; earlier files stay applied.
     */
    public function migrate(string $pluginId, string $directory): array
    {
        $files = self::files($directory);
        if ($files === []) {
            return [];
        }
        Database::boot();
        $applied = array_flip(PluginData::appliedMigrations($pluginId));
        $ran = [];
        foreach ($files as $name => $paths) {
            if (isset($applied[$name])) {
                continue;
            }
            $sql = (string) file_get_contents($paths['up']);
            try {
                PluginData::applyMigration($pluginId, $name, $sql, new DateTimeImmutable('now', new DateTimeZone('UTC')));
            } catch (Throwable $exception) {
                throw new RuntimeException("Migration {$name} of '{$pluginId}' failed: " . $exception->getMessage(), 0, $exception);
            }
            $ran[] = $name;
        }

        return $ran;
    }

    /**
     * Undoes every applied migration, newest first, with its .down.sql file when there is one; returns their names.
     *
     * With no folder (null), the records are removed without running undo
     * files; dropPrefixedTables() then removes the plugin's tables.
     *
     * @return list<string>
     * @throws RuntimeException When an undo file fails.
     */
    public function rollback(string $pluginId, ?string $directory): array
    {
        Database::boot();
        $files = $directory === null ? [] : self::files($directory);
        $undone = [];
        foreach (array_reverse(PluginData::appliedMigrations($pluginId)) as $name) {
            $downPath = $files[$name]['down'] ?? null;
            $sql = $downPath === null ? null : (string) file_get_contents($downPath);
            try {
                PluginData::revertMigration($pluginId, $name, $sql);
            } catch (Throwable $exception) {
                throw new RuntimeException("Undoing {$name} of '{$pluginId}' failed: " . $exception->getMessage(), 0, $exception);
            }
            $undone[] = $name;
        }

        return $undone;
    }

    /**
     * Drops every table whose name starts with the plugin's prefix, plugin_<id>_, and returns their names.
     *
     * This is what "Delete data" removes beyond the .down.sql files: tables,
     * with the views and foreign keys that depend on them. Functions,
     * triggers on other tables and other objects are the plugin's to remove.
     *
     * @return list<string>
     */
    public function dropPrefixedTables(string $pluginId): array
    {
        Database::boot();
        $tables = PluginData::prefixedTables(PluginApi::tablePrefix($pluginId));
        PluginData::dropTables($tables);

        return $tables;
    }
}
