<?php

/**
 * Applies, and rolls back, the Global → optional profile → character settings model on PostgreSQL; run only from bin/settings-migration.php.
 *
 * Apply takes the preview digest an operator reviewed. In one transaction it
 * locks the timeline control row, the migration row's key and the tables
 * the projection reads, reads the rows again, and refuses without writing
 * when the digest differs (stale_preview), the migration is already applied,
 * or the projection has a blocker or a difference (blocked). Otherwise it
 * writes the planned character pins and compatibility fields to core_npc
 * and to the save copies in core_npc_history (with their state_hash), adds
 * the planned Global connector settings (the legacy fallback profile row's dialogue
 * modes, voice and vision) where none is
 * stored, checks the written rows against the plan, and stores the
 * migration row (ConfigManager::SETTINGS_MIGRATION_KEY) with the exact
 * previous values and the settings it added. From then on
 * ConfigManager::settingsFallbackProfileId() is null, so every reader
 * resolves an NPC without a profile through Global, connectors included.
 *
 * Rollback restores those exact values, deletes the settings it added (only
 * while each still holds the added value) and the migration row, in one
 * transaction with the same locks, only while the read rows still give the
 * digest recorded after the apply. Any later edit, save or load changes it,
 * and the rollback is refused (changed_since_apply) rather than lose it. It
 * is refused too (default_profile_changed) when the legacy fallback
 * profile is no longer the one the apply recorded, because the restored
 * rows would then resolve through another profile.
 *
 * The legacy fallback profile is the one migration Version20270221090000
 * recorded (ConfigManager::legacyFallbackProfileId()), at its ID after that
 * migration.
 */

declare(strict_types=1);

namespace Chim\Managers\ConfigManager;

use Doctrine\DBAL\Connection;
use Doctrine\DBAL\Platforms\PostgreSQLPlatform;
use LogicException;
use RuntimeException;

final class SettingsMigration
{
    public const VERSION = 'chim.settings-migration.v2';

    public const APPLIED = 'applied';
    public const ROLLED_BACK = 'rolled_back';
    public const REFUSED = 'refused';
    public const UNCHANGED = 'unchanged';

    // Read and written in this order; the first two are only read.
    private const LOCKED_TABLES = ['core_config_setting', 'core_profiles', 'core_npc', 'core_npc_history', 'core_npc_profile_rule', 'core_narrator_definition'];
    private const CONNECTOR_TABLES = ['core_llm_connector', 'core_tts_connector', 'core_itt_connector', 'core_stt_connector'];

    private const JSON_FLAGS = JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES;

    public function __construct(
        private readonly Connection $connection,
        private readonly ConfigManager $manager = new ConfigManager(),
        private readonly ?int $defaultProfileId = null,
    ) {
        if (!$connection->getDatabasePlatform() instanceof PostgreSQLPlatform) {
            throw new LogicException('The settings migration runs on PostgreSQL only.');
        }
    }

    /**
     * Reports whether the migration is applied, without the stored previous values.
     *
     * @return array<string, mixed>
     */
    public function status(): array
    {
        $marker = $this->connection->fetchOne(
            'SELECT config_value FROM core_config_setting WHERE config_key = ?',
            [ConfigManager::SETTINGS_MIGRATION_KEY]
        );
        if ($marker === false) {
            return ['version' => self::VERSION, 'applied' => false];
        }
        $marker = json_decode((string) $marker, true, 512, JSON_THROW_ON_ERROR);

        return ['version' => $marker['version'] ?? null, 'applied' => true, 'applied_at' => $marker['applied_at'] ?? null,
            'before_digest' => $marker['before_digest'] ?? null, 'after_digest' => $marker['after_digest'] ?? null,
            'npcs' => count($marker['npcs'] ?? []), 'snapshots' => count($marker['snapshots'] ?? []), 'globals' => count($marker['globals'] ?? [])];
    }

    /**
     * Applies the plan of the reviewed preview, or refuses without writing.
     *
     * @return array<string, mixed>
     */
    public function apply(string $expectedDigest): array
    {
        return $this->locked(function () use ($expectedDigest): array {
            $defaultId = $this->defaultId();
            $snapshot = SettingsProjection::readRows($this->connection);
            if ($snapshot['applied']) {
                return ['outcome' => self::UNCHANGED, 'reason' => 'already_applied'];
            }
            $digest = SettingsProjection::digest($snapshot, $defaultId);
            if (!hash_equals($digest, $expectedDigest)) {
                return ['outcome' => self::REFUSED, 'reason' => 'stale_preview', 'preview_digest' => $digest];
            }
            $report = SettingsProjection::project($snapshot, $this->manager, $defaultId);
            if (!$report['activation']['allowed']) {
                return ['outcome' => self::REFUSED, 'reason' => 'blocked', 'blockers' => $report['blockers'],
                    'mismatches' => $report['parity']['mismatches'], 'reader_mismatches' => $report['parity']['legacy_php_reader_mismatches']];
            }
            $proposed = $report['proposed'];
            $npcs = [];
            foreach (array_keys($proposed['character_pins'] + $proposed['profile_compat']) as $characterId) {
                $npcs[$characterId] = $this->writeNpc((int) $characterId, $proposed['character_pins'][$characterId] ?? [],
                    $proposed['profile_compat'][$characterId] ?? [], $defaultId);
            }
            $snapshots = [];
            foreach ($proposed['snapshot_translations'] as $translation) {
                $snapshots[] = $this->writeSnapshot($translation, $defaultId);
            }
            // Only settings that are not stored are planned; the insert fails rather than replace one.
            $globals = $proposed['global_connectors'];
            foreach ($globals as $key => $value) {
                $this->connection->executeStatement(
                    'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (?, CAST(? AS jsonb), NOW())',
                    [$key, json_encode($value, self::JSON_FLAGS)]
                );
            }
            $this->checkWritten($snapshot, $proposed, $defaultId);

            $marker = ['version' => self::VERSION, 'projection' => SettingsProjection::versionOf($snapshot), 'default_profile_id' => $defaultId,
                'applied_at' => gmdate('Y-m-d\TH:i:s\Z'), 'before_digest' => $digest, 'npcs' => $npcs, 'snapshots' => $snapshots,
                'globals' => $globals];
            $this->connection->executeStatement(
                'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (?, CAST(? AS jsonb), NOW())',
                [ConfigManager::SETTINGS_MIGRATION_KEY, json_encode($marker, self::JSON_FLAGS)]
            );
            $after = SettingsProjection::digest(SettingsProjection::readRows($this->connection), $defaultId);
            $this->connection->executeStatement(
                "UPDATE core_config_setting SET config_value = config_value || jsonb_build_object('after_digest', CAST(? AS text)) WHERE config_key = ?",
                [$after, ConfigManager::SETTINGS_MIGRATION_KEY]
            );

            return ['outcome' => self::APPLIED, 'before_digest' => $digest, 'after_digest' => $after,
                'npcs' => count($npcs), 'snapshots' => count($snapshots), 'globals' => count($globals)];
        });
    }

    /**
     * Restores the exact values the apply replaced, or refuses without writing when anything changed since.
     *
     * @return array<string, mixed>
     */
    public function rollback(): array
    {
        return $this->locked(function (): array {
            $stored = $this->connection->fetchOne(
                'SELECT config_value FROM core_config_setting WHERE config_key = ? FOR UPDATE',
                [ConfigManager::SETTINGS_MIGRATION_KEY]
            );
            if ($stored === false) {
                return ['outcome' => self::UNCHANGED, 'reason' => 'not_applied'];
            }
            $marker = json_decode((string) $stored, true, 512, JSON_THROW_ON_ERROR);
            if (($marker['version'] ?? null) !== self::VERSION || !is_string($marker['after_digest'] ?? null) || !is_int($marker['default_profile_id'] ?? null)
                || !is_array($marker['globals'] ?? null)) {
                return ['outcome' => self::REFUSED, 'reason' => 'unknown_migration_record'];
            }
            $defaultId = $marker['default_profile_id'];
            // The restored rows resolve unassigned NPCs through the configured profile, so it must be the one they were read with.
            if ($defaultId !== $this->defaultId()) {
                return ['outcome' => self::REFUSED, 'reason' => 'default_profile_changed',
                    'applied_default_profile_id' => $defaultId, 'configured_default_profile_id' => $this->defaultId()];
            }
            $current = SettingsProjection::digest(SettingsProjection::readRows($this->connection), $defaultId);
            if (!hash_equals($marker['after_digest'], $current)) {
                return ['outcome' => self::REFUSED, 'reason' => 'changed_since_apply'];
            }
            foreach ($marker['npcs'] as $characterId => $npc) {
                $this->expectOne($this->connection->executeStatement(
                    'UPDATE core_npc SET metadata = CAST(? AS jsonb) WHERE character_id = ? AND metadata::text IS NOT DISTINCT FROM ?',
                    [$npc['before'], (int) $characterId, $npc['after']]
                ), "npc #{$characterId}");
            }
            foreach ($marker['snapshots'] as $copy) {
                $this->expectOne($this->connection->executeStatement(
                    "UPDATE core_npc_history SET state = jsonb_set(state, '{metadata}', CAST(? AS jsonb)), state_hash = ? "
                    . 'WHERE character_id = ? AND saved_gamets = ? AND state_hash = ?',
                    [$copy['metadata_before'], $copy['state_hash_before'], $copy['character_id'], $copy['saved_gamets'], $copy['state_hash_after']]
                ), "npc #{$copy['character_id']} save copy {$copy['saved_gamets']}");
            }
            // Only the settings the apply added, and only while each still holds the value it added.
            foreach ($marker['globals'] as $key => $value) {
                $this->expectOne($this->connection->executeStatement(
                    'DELETE FROM core_config_setting WHERE config_key = ? AND config_value = CAST(? AS jsonb)',
                    [(string) $key, json_encode($value, self::JSON_FLAGS)]
                ), "Global setting {$key}");
            }
            $this->connection->executeStatement('DELETE FROM core_config_setting WHERE config_key = ?', [ConfigManager::SETTINGS_MIGRATION_KEY]);
            $restored = SettingsProjection::digest(SettingsProjection::readRows($this->connection), $defaultId);
            if (!hash_equals($marker['before_digest'], $restored)) {
                throw new RuntimeException('The rollback did not restore the rows read before the apply; nothing was changed.');
            }

            return ['outcome' => self::ROLLED_BACK, 'digest' => $restored, 'npcs' => count($marker['npcs']), 'snapshots' => count($marker['snapshots']),
                'globals' => count($marker['globals'])];
        });
    }

    /**
     * Runs $work in one transaction after the locks, in the order workers and loads take theirs: control row, then the migration key, then the tables.
     *
     * A refusal rolls back, so it never writes; an exception rolls back too.
     */
    private function locked(callable $work): array
    {
        if ($this->connection->isTransactionActive()) {
            throw new LogicException('The settings migration needs its own transaction.');
        }
        $this->connection->beginTransaction();
        try {
            $schema = $this->connection->createSchemaManager();
            if ($schema->tablesExist(['core_timeline_control'])) {
                $this->connection->executeQuery('SELECT control_revision FROM core_timeline_control WHERE control_id = 1 FOR UPDATE')->free();
            }
            // The key lock ConfigSettingDAO::update() takes; worker captures and publications hold it shared (settingsFallbackProfileId()).
            $this->connection->executeStatement(
                "SELECT pg_advisory_xact_lock(hashtext('chim.config'), hashtext(CAST(? AS text)))",
                [ConfigManager::SETTINGS_MIGRATION_KEY]
            );
            $tables = array_values(array_filter(self::LOCKED_TABLES, static fn (string $table): bool => $schema->tablesExist([$table])));
            $this->connection->executeStatement('LOCK TABLE ' . implode(', ', $tables) . ' IN EXCLUSIVE MODE');
            $this->connection->executeStatement('LOCK TABLE ' . implode(', ', self::CONNECTOR_TABLES) . ' IN SHARE MODE');
            $result = $work();
        } catch (\Throwable $exception) {
            $this->connection->rollBack();
            throw $exception;
        }
        if (in_array($result['outcome'], [self::APPLIED, self::ROLLED_BACK], true)) {
            $this->connection->commit();
        } else {
            $this->connection->rollBack();
        }

        return $result;
    }

    /** Adds the pins and the compatibility field to one unassigned NPC; returns its exact previous and new metadata. */
    private function writeNpc(int $characterId, array $pins, array $compat, int $defaultId): array
    {
        $before = $this->connection->fetchOne('SELECT metadata::text FROM core_npc WHERE character_id = ? AND profile_id IS NULL', [$characterId]);
        if ($before === false) {
            throw new RuntimeException("npc #{$characterId} is no longer unassigned.");
        }
        [$expression, $parameters] = $this->merged('metadata', $pins, $compat, $defaultId);
        $this->expectOne($this->connection->executeStatement(
            "UPDATE core_npc SET metadata = {$expression} WHERE character_id = ? AND metadata::text IS NOT DISTINCT FROM ? AND " . self::takesPins('metadata'),
            [...$parameters, $characterId, $before]
        ), "npc #{$characterId}");

        return ['before' => $before, 'after' => $this->connection->fetchOne('SELECT metadata::text FROM core_npc WHERE character_id = ?', [$characterId])];
    }

    /** Translates one save copy's metadata and recomputes its state_hash; returns what a rollback needs. */
    private function writeSnapshot(array $translation, int $defaultId): array
    {
        $key = [$translation['character_id'], $translation['saved_gamets']];
        $row = $this->connection->fetchAssociative(
            "SELECT state->'metadata' AS metadata, state_hash FROM core_npc_history WHERE character_id = ? AND saved_gamets = ? AND state->'metadata' IS NOT NULL",
            $key
        );
        if ($row === false) {
            throw new RuntimeException("npc #{$key[0]} save copy {$key[1]} has no metadata to translate.");
        }
        [$expression, $parameters] = $this->merged("state->'metadata'", $translation['pins'], $translation['compat'], $defaultId);
        $this->expectOne($this->connection->executeStatement(
            "UPDATE core_npc_history SET state = jsonb_set(state, '{metadata}', {$expression}) "
            . "WHERE character_id = ? AND saved_gamets = ? AND state_hash = ? AND state->'metadata' IS NOT NULL AND " . self::takesPins("state->'metadata'"),
            [...$parameters, ...$key, $row['state_hash']]
        ), "npc #{$key[0]} save copy {$key[1]}");
        // As a save computes it, so a restore and the next save compare the translated copy correctly.
        $this->connection->executeStatement('UPDATE core_npc_history SET state_hash = md5(state::text) WHERE character_id = ? AND saved_gamets = ?', $key);
        $after = $this->connection->fetchOne('SELECT state_hash FROM core_npc_history WHERE character_id = ? AND saved_gamets = ?', $key);

        return ['character_id' => $key[0], 'saved_gamets' => $key[1], 'metadata_before' => (string) $row['metadata'],
            'state_hash_before' => $row['state_hash'], 'state_hash_after' => $after];
    }

    /**
     * Returns the SQL that adds pins to the "settings" object of a metadata value and the compatibility field beside it, with its parameters.
     *
     * A JSON null or SQL NULL value becomes an object; anything else must
     * already be an object with an object or no "settings" (takesPins()).
     *
     * @return array{0: string, 1: list<mixed>}
     */
    private function merged(string $column, array $pins, array $compat, int $defaultId): array
    {
        $expression = "(CASE WHEN jsonb_typeof({$column}) = 'object' THEN {$column} ELSE '{}'::jsonb END)";
        $parameters = [];
        if ($pins !== []) {
            $expression = "jsonb_set({$expression}, '{settings}', COALESCE({$expression}->'settings', '{}'::jsonb) || CAST(? AS jsonb))";
            $parameters[] = json_encode($pins, self::JSON_FLAGS);
        }
        if ($compat !== []) {
            $expression = "({$expression} || jsonb_build_object(CAST(? AS text), CAST(? AS jsonb)))";
            $parameters[] = ConfigManager::COMPAT_PROFILE_FIELD;
            $parameters[] = json_encode(['profile_id' => $defaultId, ConfigManager::OVERRIDES_FIELD => $compat], self::JSON_FLAGS);
        }

        return [$expression, $parameters];
    }

    private static function takesPins(string $column): string
    {
        return "(jsonb_typeof({$column}) IS NULL OR jsonb_typeof({$column}) IN ('object', 'null')) "
            . "AND (jsonb_typeof({$column}->'settings') IS NULL OR jsonb_typeof({$column}->'settings') = 'object')";
    }

    /** Reads the rows again and requires each written metadata value and Global setting to be the one the projection planned. */
    private function checkWritten(array $before, array $proposed, int $defaultId): void
    {
        $after = SettingsProjection::readRows($this->connection);
        if (!self::same($before['global'] + $proposed['global_connectors'], $after['global'])) {
            throw new RuntimeException('The Global connector settings were not written as planned; nothing was changed.');
        }
        $planned = static function (?array $metadata, array $pins, array $compat) use ($defaultId): array {
            $metadata ??= [];
            if ($pins !== []) {
                $metadata[ConfigManager::OVERRIDES_FIELD] = ($metadata[ConfigManager::OVERRIDES_FIELD] ?? []) + $pins;
            }
            if ($compat !== []) {
                $metadata[ConfigManager::COMPAT_PROFILE_FIELD] = ['profile_id' => $defaultId, ConfigManager::OVERRIDES_FIELD => $compat];
            }

            return $metadata;
        };
        foreach (array_keys($proposed['character_pins'] + $proposed['profile_compat']) as $characterId) {
            $expected = $planned($before['npcs'][$characterId]['metadata'], $proposed['character_pins'][$characterId] ?? [], $proposed['profile_compat'][$characterId] ?? []);
            if (!self::same($expected, $after['npcs'][$characterId]['metadata'])) {
                throw new RuntimeException("npc #{$characterId} was not written as planned; nothing was changed.");
            }
        }
        $copies = [];
        foreach ($before['history'] as $index => $copy) {
            $copies[$copy['character_id'] . ':' . $copy['saved_gamets']] = [$copy, $after['history'][$index]];
        }
        foreach ($proposed['snapshot_translations'] as $translation) {
            [$copy, $written] = $copies[$translation['character_id'] . ':' . $translation['saved_gamets']];
            if (!self::same($planned($copy['metadata'], $translation['pins'], $translation['compat']), $written['metadata'])) {
                throw new RuntimeException("npc #{$copy['character_id']} save copy {$copy['saved_gamets']} was not written as planned; nothing was changed.");
            }
        }
    }

    /** Compares decoded JSON objects regardless of key order, with strict scalar types. */
    private static function same(mixed $left, mixed $right): bool
    {
        if (!is_array($left) || !is_array($right)) {
            return $left === $right;
        }
        if (array_is_list($left) !== array_is_list($right) || count($left) !== count($right)) {
            return false;
        }
        foreach ($left as $key => $value) {
            if (!array_key_exists($key, $right) || !self::same($value, $right[$key])) {
                return false;
            }
        }

        return true;
    }

    private function expectOne(int|string $count, string $owner): void
    {
        if ((int) $count !== 1) {
            throw new RuntimeException("{$owner} changed while it was being written; nothing was changed.");
        }
    }

    /** The legacy fallback profile's ID; 0, which no profile has, when there is none. */
    private function defaultId(): int
    {
        return $this->defaultProfileId ?? ConfigManager::legacyFallbackProfileId() ?? 0;
    }
}
