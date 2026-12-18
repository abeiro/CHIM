<?php

/**
 * The database side of plugins: each plugin's own schema, the limited role its SQL runs as, statement timeouts, and
 * the schema backup made before migrations.
 *
 * Every plugin owns the schema plugin_<id in snake_case>. Its SQL (database() calls, migrations and undo files)
 * runs through PluginData::asPlugin(): its schema first on the search path, a statement timeout, and the role
 * chim_plugins when the login can switch to it. That role may do anything in plugin schemas and only read the core
 * schema, apart from a short write allowlist guarded per plugin (its own key of core_npc.plugins_data and its own
 * core_oghma_custom rows, Version20270224090000), so a plugin's SQL mistake cannot change or drop CHIM's own data.
 * Core API writes (core(), stores, NPC data, memories, events) keep running as the login.
 *
 * This guards against mistakes. It is not a security sandbox: plugin PHP runs inside CHIM and is trusted.
 *
 * When the login may not create or join the role, plugin SQL keeps the login's own rights; each plugin still gets
 * its own schema, and status() says so for Server Plugins and /api/v1/health/db.
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager;

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\PluginData;
use Chim\Lib\Logger;
use Chim\Managers\DatabaseBackups\PgTools;
use RuntimeException;
use Throwable;

final class PluginSchemas
{
    public const ROLE = 'chim_plugins';

    // Statement timeouts of plugin SQL: hooks the game waits on, routes and pages; deferred events, workers and the
    // install, upgrade and uninstall steps; migrations and undo files.
    public const SYNC_TIMEOUT_MS = 2000;
    public const BACKGROUND_TIMEOUT_MS = 30000;
    public const MIGRATION_TIMEOUT_MS = 300000;

    // Schema backups kept per plugin; older ones are deleted after a new one is written.
    public const KEEP_BACKUPS = 5;

    // Whether this process can use ROLE; null until first asked.
    private static ?bool $roleUsable = null;

    // The timeout withTimeout() set for the plugin code running now, or null for SYNC_TIMEOUT_MS.
    private static ?int $timeoutMs = null;

    /** @var array<string, int> Plugin id => statement timeouts noted and not yet counted as a failure. */
    private static array $timeouts = [];

    /**
     * Returns a plugin's schema: "plugin_" and the id with hyphens as underscores, at most 63 bytes.
     */
    public static function schemaOf(string $pluginId): string
    {
        return 'plugin_' . str_replace('-', '_', $pluginId);
    }

    /**
     * Returns the role plugin SQL runs as, or null when the login cannot use it. Checked once per process.
     */
    public static function role(): ?string
    {
        if (self::$roleUsable === null) {
            Database::boot();
            try {
                self::$roleUsable = PluginData::usableRole(self::ROLE);
            } catch (Throwable $exception) {
                Logger::log(Logger::WARN, 'Plugins', 'Could not check the ' . self::ROLE . ' role: ' . $exception->getMessage());
                self::$roleUsable = false;
            }
        }

        return self::$roleUsable ? self::ROLE : null;
    }

    /**
     * Creates and joins the role and lets it read the core tables, as far as the login may, then prepares the
     * schemas of the given plugins. Never throws for missing rights.
     *
     * @param list<string> $pluginIds
     */
    public static function setUp(array $pluginIds): void
    {
        Database::boot();
        try {
            PluginData::setUpRole(self::ROLE);
        } catch (Throwable $exception) {
            Logger::log(Logger::WARN, 'Plugins', 'Could not set up the ' . self::ROLE . ' role: ' . $exception->getMessage());
        }
        self::$roleUsable = null;
        foreach ($pluginIds as $pluginId) {
            self::prepare($pluginId);
        }
    }

    /**
     * Creates a plugin's schema when it is missing and, when the role is usable, hands the schema to it.
     */
    public static function prepare(string $pluginId): void
    {
        Database::boot();
        $schema = self::schemaOf($pluginId);
        PluginData::createSchema($schema);
        $role = self::role();
        if ($role === null) {
            return;
        }
        try {
            PluginData::giveSchemaTo($schema, $role);
        } catch (Throwable $exception) {
            Logger::log(Logger::WARN, 'Plugins', "Could not give schema {$schema} to {$role}: " . $exception->getMessage());
        }
    }

    /**
     * Tells whether plugin SQL runs as the limited role, and what to do when it does not.
     *
     * @return array{guarded: bool, role: string, message: string|null}
     */
    public static function status(): array
    {
        if (self::role() !== null) {
            return ['guarded' => true, 'role' => self::ROLE, 'message' => null];
        }
        $user = PluginData::connectionSettings()['user'];
        $login = '"' . str_replace('"', '""', $user) . '"';

        return [
            'guarded' => false,
            'role' => self::ROLE,
            'message' => "Plugin SQL runs with CHIM's full database rights, because the database account {$user} cannot use the "
                . self::ROLE . ' role. Plugins still keep their tables in their own schemas. To guard CHIM\'s own tables from '
                . 'plugin mistakes, run this as a PostgreSQL superuser, then press Scan on Server Plugins: CREATE ROLE '
                . self::ROLE . ' NOLOGIN; GRANT ' . self::ROLE . " TO {$login};",
        ];
    }

    /**
     * Returns the statement timeout of plugin SQL running now, in milliseconds.
     */
    public static function timeoutMs(): int
    {
        return PluginHost::inSynchronousHook() ? self::SYNC_TIMEOUT_MS : (self::$timeoutMs ?? self::SYNC_TIMEOUT_MS);
    }

    /**
     * Runs plugin code with another statement timeout for its SQL, such as BACKGROUND_TIMEOUT_MS for a worker.
     *
     * @template T
     * @param callable(): T $work
     * @return T
     */
    public static function withTimeout(int $timeoutMs, callable $work): mixed
    {
        $previous = self::$timeoutMs;
        self::$timeoutMs = $timeoutMs;
        try {
            return $work();
        } finally {
            self::$timeoutMs = $previous;
        }
    }

    /**
     * Notes that PostgreSQL stopped a plugin's SQL at its statement timeout; the host counts it as a failure.
     */
    public static function noteTimeout(string $pluginId): void
    {
        self::$timeouts[$pluginId] = (self::$timeouts[$pluginId] ?? 0) + 1;
    }

    /**
     * Returns and forgets how many statement timeouts of a plugin were noted.
     */
    public static function takeTimeouts(string $pluginId): int
    {
        $count = self::$timeouts[$pluginId] ?? 0;
        unset(self::$timeouts[$pluginId]);

        return $count;
    }

    /**
     * Saves a copy of a plugin's schema before migrations change it; returns the file, or null when nothing was saved.
     *
     * The file is <directory>/<id>/<id>-<version>-<UTC time>.dump, a pg_dump archive of the schema that
     * pg_restore loads back, or .sql with only the rows as COPY blocks when pg_dump cannot run. A schema without
     * tables is not saved. The newest KEEP_BACKUPS files of each plugin stay. A backup that fails is logged and the
     * install goes on.
     */
    public static function backup(string $directory, string $pluginId, string $version): ?string
    {
        $schema = self::schemaOf($pluginId);
        try {
            Database::boot();
            if (PluginData::schemaTables($schema) === []) {
                return null;
            }
            $folder = rtrim($directory, '/\\') . DIRECTORY_SEPARATOR . $pluginId;
            if (!is_dir($folder) && !@mkdir($folder, 0750, true) && !is_dir($folder)) {
                throw new RuntimeException("{$folder} cannot be created.");
            }
            $base = $folder . DIRECTORY_SEPARATOR . $pluginId . '-' . $version . '-' . gmdate('Ymd\THis\Z');
            try {
                $settings = PluginData::connectionSettings();
                PgTools::execute([
                    PgTools::program('pg_dump'), '--format=custom', '--no-password', '--schema=' . $schema,
                    '--host=' . $settings['host'], '--port=' . $settings['port'], '--username=' . $settings['user'],
                    '--dbname=' . $settings['dbname'], '--file=' . $base . '.dump',
                ], 'pg_dump', $settings['password']);
                $file = $base . '.dump';
            } catch (Throwable $dumpError) {
                @unlink($base . '.dump');
                $file = $base . '.sql';
                $stream = @fopen($file, 'xb');
                if ($stream === false) {
                    throw new RuntimeException("{$file} cannot be written.");
                }
                try {
                    fwrite($stream, "-- Rows of schema {$schema} ({$pluginId} {$version}). Load with psql into the existing tables.\n\n");
                    PluginData::copySchemaData($schema, $stream);
                } finally {
                    fclose($stream);
                }
                Logger::log(Logger::WARN, 'Plugins', "pg_dump could not back up {$schema} (" . $dumpError->getMessage() . '); saved its rows instead.');
            }
            self::prune($folder, $pluginId);
            Logger::log(Logger::INFO, 'Plugins', "Backed up schema {$schema} of '{$pluginId}' {$version} to {$file} before its migrations.");

            return $file;
        } catch (Throwable $exception) {
            Logger::log(Logger::WARN, 'Plugins', "Could not back up schema {$schema} of '{$pluginId}' before its migrations: " . $exception->getMessage());

            return null;
        }
    }

    /**
     * Deletes all but the newest KEEP_BACKUPS backups of a plugin.
     */
    private static function prune(string $folder, string $pluginId): void
    {
        $files = array_merge(glob($folder . DIRECTORY_SEPARATOR . $pluginId . '-*.dump') ?: [], glob($folder . DIRECTORY_SEPARATOR . $pluginId . '-*.sql') ?: []);
        usort($files, static fn (string $a, string $b): int => [filemtime($b), $b] <=> [filemtime($a), $a]);
        foreach (array_slice($files, self::KEEP_BACKUPS) as $old) {
            @unlink($old);
        }
    }
}
