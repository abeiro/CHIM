<?php

/**
 * Previews the Global → optional profile → character settings model against the stored configuration, without writing.
 *
 * The legacy result is what runtime resolves before SettingsMigration is
 * applied: ConfigManager::explain() with the default-profile fallback for
 * behaviour settings, NpcDialogueModel::forProfile() for the four dialogue
 * modes, NpcVoice for the voice connector and NpcVision for vision. The
 * proposal keeps every stored Global value, and adds the Global connector
 * settings (ConfigManager::DIALOGUE_CONNECTORS, NPC_TTS_CONNECTOR_ID and
 * VISION_CONNECTOR_ID) from the default
 * profile row, which runtime reads as Global until the apply, so a read
 * without a character is unchanged. While dialogue.connector.global_only is
 * stored as true, dialogue, voice and vision already read those Global rows,
 * so the default profile columns are not copied over them. Where the default profile holds a valid
 * setting value that differs from Global, an unassigned character that
 * inherits it gets a character pin with that value, or, for a profile-only
 * setting, the compatibility field ConfigManager::COMPAT_PROFILE_FIELD. Retained save
 * copies that a load would restore unassigned get the same translation.
 * Every other stored row, ID, assignment, voice and invalid value is kept.
 * The migrated resolver and the legacy resolver are both run on the projected
 * data, and every NPC, retained save copy and narrator definition is compared
 * with the legacy outcome. SettingsMigration applies the plan only when it
 * has no blocker and no difference.
 *
 * The NPC defaults profile (ConfigManager::NPC_DEFAULTS_ROLE) is the level
 * below every profile in both models, so a pin is planned only where the
 * default profile differs from what an unassigned character would otherwise
 * inherit: the defaults profile's value, else Global. The defaults row is no
 * named profile and is read into the snapshot only once it holds anything,
 * so while it is empty snapshots and digests stay v4's and a rollback of an
 * apply made before it existed still matches.
 */

declare(strict_types=1);

namespace Chevo\Managers\ConfigManager;

use Chevo\Managers\CharacterManager\NpcDialogueModel;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\Platforms\PostgreSQLPlatform;
use LogicException;

final class SettingsProjection
{
    // The digest version while the NPC defaults profile is empty or absent: such snapshots, and so their digests, are exactly v4's.
    public const VERSION = 'chevo.settings-projection.v4';
    // The digest version once the NPC defaults profile holds anything; the snapshot then has an npc_defaults entry.
    public const VERSION_NPC_DEFAULTS = 'chevo.settings-projection.v5';

    // Profile columns of each dialogue mode, as NpcDialogueModel::SLOTS.
    private const DIALOGUE_COLUMNS = NpcDialogueModel::SLOTS;

    // Columns that runtime does not resolve through this model; the projection never writes them.
    public const RETAINED_PROFILE_FIELDS = ['label', 'llm_formatter_id', 'llm_fallback_id', 'diary_connector_id', 'slot', 'prompt'];

    // What each part of the report shows. Nothing is observed at runtime.
    public const EVIDENCE = [
        'legacy' => 'Modeled: the PHP resolvers with the default-profile fallback, mirrored on the read rows (settings value and legacy_source, connectors).',
        'proposed' => 'Projected: the migrated resolver (no default-profile fallback, the compatibility field for profile-only values, the Global connector settings) on the data an apply writes.',
        'stored_voice_id' => 'Stored: core_npc.voiceid, with the resolved TTS connector ID; no provider, request or race is checked.',
        'legacy_sql' => 'Modeled: the enabled test of the middle-term SQL before it read the PHP value (exact key, no trimming), with the NPC defaults profile below the profile; the active flag and actor link are not modeled.',
        'npc_defaults' => 'Stored: the NPC defaults profile (core_profiles.settings_role npc_defaults), read only when it holds anything; it is the level below every profile, so pins keep only values that differ from it, or from Global where it is open.',
    ];

    // What the applied model still leaves as it was; see README.md, "Settings migration".
    public const LIMITATIONS = [
        'global_connectors' => 'The default profile row keeps its connector columns, but once applied NPCs without a profile read the Global connector settings (source global) seeded from it; later edits of either do not follow each other. An NPC assigned to the default profile reads that profile (source npc_profile).',
        'connector_ui' => 'The Global connector settings are plain settings in the editor; its Response Connectors panel still edits the default profile row.',
        'editor' => 'The editor wire contract is unchanged: an unassigned NPC shows its pins as NPC overrides, and kept profile-only values as its profile level.',
        'retained_references' => 'Profile deletion checks core_npc and profile rules but not core_npc_history or core_narrator_definition.',
        'absent_columns' => 'A save copy without profile_id or metadata restores the live column as it is at the load. It is never rewritten; it blocks the apply when its outcome would depend on that column (snapshot_sparse_ambiguous).',
        'assignment_after_apply' => 'A pin is an NPC override: an NPC pinned while unassigned keeps the pin over a profile assigned to it later, where it used to inherit that profile.',
        'offline' => 'Run apply and rollback with the server and workers stopped. Concurrent writers wait, or PostgreSQL ends one transaction on a deadlock and nothing is written.',
    ];

    /**
     * Reads the stored configuration in one read-only snapshot and projects it.
     *
     * @return array<string, mixed>
     */
    public static function preview(Connection $connection, ?ConfigManager $manager = null, ?int $defaultProfileId = null): array
    {
        return self::project(self::read($connection), $manager ?? new ConfigManager(), $defaultProfileId ?? ConfigManager::defaultProfileId());
    }

    /**
     * Reads the rows the projection needs, without connector secrets, in one read-only transaction.
     *
     * @return array<string, mixed>
     */
    public static function read(Connection $connection): array
    {
        if ($connection->isTransactionActive()) {
            throw new LogicException('The settings projection needs its own read-only transaction.');
        }
        $connection->beginTransaction();
        try {
            if ($connection->getDatabasePlatform() instanceof PostgreSQLPlatform) {
                $connection->executeStatement('SET TRANSACTION ISOLATION LEVEL REPEATABLE READ, READ ONLY');
            }

            return self::readRows($connection);
        } finally {
            $connection->rollBack();
        }
    }

    /**
     * Reads the rows in the caller's transaction; SettingsMigration calls it with the tables locked.
     *
     * The migration row is not a Global value: only whether it exists is read.
     * Metadata keeps its shape and a hash of its stored text, and save copies
     * a hash of their state, so the digest sees any change.
     *
     * @return array<string, mixed>
     */
    public static function readRows(Connection $connection): array
    {
        $tables = [];
        foreach (['core_npc_history', 'core_npc_profile_rule', 'core_narrator_definition'] as $table) {
            $tables[$table] = $connection->createSchemaManager()->tablesExist([$table]);
        }
        // Not part of the snapshot: before migration Version20261125120000 there is no role column and no defaults row.
        $roles = array_key_exists('settings_role', array_change_key_case($connection->createSchemaManager()->listTableColumns('core_profiles')));

        $global = [];
        $applied = false;
        // The migration row's value holds every previous value it replaced: it is not read.
        foreach ($connection->fetchAllAssociative(
            'SELECT config_key, CASE WHEN config_key = ? THEN NULL ELSE config_value END AS config_value FROM core_config_setting ORDER BY config_key',
            [ConfigManager::SETTINGS_MIGRATION_KEY]
        ) as $row) {
            if ($row['config_key'] === ConfigManager::SETTINGS_MIGRATION_KEY) {
                $applied = true;
                continue;
            }
            $global[(string) $row['config_key']] = self::decode($row['config_value'], false);
        }
        $profiles = [];
        foreach ($connection->fetchAllAssociative(
            'SELECT id, label, tts_connector_id, itt_connector_id, llm_primary_id, llm_secondary_id, llm_tertiary_id, llm_quaternary_id, metadata '
            // The NPC defaults row is no named profile: it never counts as one, nor against fresh data.
            . 'FROM core_profiles ' . ($roles ? 'WHERE settings_role IS NULL ' : '') . 'ORDER BY id'
        ) as $row) {
            $slots = [];
            foreach (self::DIALOGUE_COLUMNS as $mode => $column) {
                $slots[$mode] = self::id($row[$column]);
            }
            $profiles[(int) $row['id']] = [
                'label' => $row['label'], 'dialogue' => $slots, 'tts' => self::id($row['tts_connector_id']),
                'itt' => self::id($row['itt_connector_id']), 'metadata' => self::decode($row['metadata']),
            ];
        }
        $npcs = [];
        foreach ($connection->fetchAllAssociative(
            'SELECT character_id, canonical_name, profile_id, metadata, voiceid FROM core_npc ORDER BY character_id'
        ) as $row) {
            $npcs[(int) $row['character_id']] = [
                'name' => $row['canonical_name'], 'profile_id' => self::id($row['profile_id']),
                'metadata' => self::decode($row['metadata']), 'voice' => $row['voiceid'],
                'metadata_shape' => self::shape(self::decodeObjects($row['metadata'])),
                'metadata_sha' => $row['metadata'] === null ? null : sha1((string) $row['metadata']),
            ];
        }
        $history = [];
        if ($tables['core_npc_history']) {
            foreach ($connection->fetchAllAssociative(
                'SELECT character_id, saved_gamets, state_hash, state FROM core_npc_history ORDER BY character_id, saved_gamets'
            ) as $row) {
                $state = self::decode($row['state']) ?? [];
                $objects = self::decodeObjects($row['state']);
                $history[] = [
                    'character_id' => (int) $row['character_id'], 'saved_gamets' => (int) $row['saved_gamets'],
                    // A restore keeps the current column when an old copy lacks it.
                    'has_profile_id' => array_key_exists('profile_id', $state), 'profile_id' => self::id($state['profile_id'] ?? null),
                    'has_metadata' => array_key_exists('metadata', $state),
                    'metadata' => is_array($state['metadata'] ?? null) ? $state['metadata'] : null,
                    'metadata_shape' => self::shape(is_object($objects) ? ($objects->metadata ?? null) : null),
                    'state_hash' => $row['state_hash'], 'state_sha' => sha1((string) $row['state']),
                ];
            }
        }
        $rules = [];
        if ($tables['core_npc_profile_rule']) {
            foreach ($connection->fetchAllAssociative('SELECT id, profile_id FROM core_npc_profile_rule ORDER BY id') as $row) {
                $rules[] = ['id' => (int) $row['id'], 'profile_id' => self::id($row['profile_id'])];
            }
        }
        $narrators = [];
        if ($tables['core_narrator_definition']) {
            foreach ($connection->fetchAllAssociative(
                'SELECT playthrough_id, narrator_id, definition_id, settings FROM core_narrator_definition ORDER BY playthrough_id, narrator_id, definition_id'
            ) as $row) {
                $settings = self::decode($row['settings']) ?? [];
                $narrators[] = [
                    'playthrough_id' => (string) $row['playthrough_id'], 'narrator_id' => (string) $row['narrator_id'],
                    'definition_id' => (string) $row['definition_id'], 'profile_id' => self::id($settings['profile_id'] ?? null),
                ];
            }
        }
        $connectors = [];
        foreach (['llm', 'tts', 'itt', 'stt'] as $type) {
            $connectors[$type] = array_map('intval', $connection->fetchFirstColumn("SELECT id FROM core_{$type}_connector ORDER BY id"));
        }

        $snapshot = compact('tables', 'applied', 'global', 'profiles', 'npcs', 'history', 'rules', 'narrators', 'connectors');
        // Only once it holds anything, so an empty defaults row leaves the snapshot, and its v4 digest, as they were.
        $defaults = $roles ? $connection->fetchOne('SELECT metadata FROM core_profiles WHERE settings_role = ?', [ConfigManager::NPC_DEFAULTS_ROLE]) : false;
        $metadata = $defaults === false ? null : self::decode($defaults);
        if ($metadata !== null && $metadata !== []) {
            $snapshot['npc_defaults'] = ['metadata' => $metadata];
        }

        return $snapshot;
    }

    /** The version a snapshot's digest and report carry: v4 without NPC defaults, v5 with them. */
    public static function versionOf(array $snapshot): string
    {
        return array_key_exists('npc_defaults', $snapshot) ? self::VERSION_NPC_DEFAULTS : self::VERSION;
    }

    /**
     * Projects a snapshot from read(): legacy outcome, proposed data, parity and anomalies.
     *
     * @param array<string, mixed> $snapshot
     * @return array<string, mixed>
     */
    public static function project(array $snapshot, ConfigManager $manager, int $defaultProfileId): array
    {
        return (new SettingsProjectionRun($snapshot, $manager, $defaultProfileId))->report();
    }

    /**
     * Returns the canonical digest of the modeled inputs: version, default profile ID and snapshot.
     *
     * SettingsMigration refuses an apply whose preview digest is stale, and a
     * rollback when the data changed after the apply.
     */
    public static function digest(array $snapshot, int $defaultProfileId): string
    {
        $inputs = ['version' => self::versionOf($snapshot), 'default_profile_id' => $defaultProfileId, 'snapshot' => $snapshot];

        return hash('sha256', json_encode(self::canonical($inputs), JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION | JSON_UNESCAPED_UNICODE));
    }

    private static function canonical(mixed $value): mixed
    {
        if (!is_array($value)) {
            return $value;
        }
        if (!array_is_list($value)) {
            ksort($value, SORT_STRING);
        }

        return array_map(self::canonical(...), $value);
    }

    /** Decodes a JSON column; non-object values become null unless scalars are wanted. */
    private static function decode(mixed $json, bool $objectOnly = true): mixed
    {
        if ($json === null) {
            return null;
        }
        $value = is_string($json) ? json_decode($json, true) : $json;

        return $objectOnly && !is_array($value) ? null : $value;
    }

    /** Decodes a JSON column with objects kept apart from lists. */
    private static function decodeObjects(mixed $json): mixed
    {
        return is_string($json) ? json_decode($json) : null;
    }

    /** object, null (SQL or JSON null) or other: only the first two can take a pin without replacing a value. */
    private static function shape(mixed $value): string
    {
        return $value === null ? 'null' : (is_object($value) ? 'object' : 'other');
    }

    private static function id(mixed $value): ?int
    {
        return $value === null ? null : (int) $value;
    }
}
