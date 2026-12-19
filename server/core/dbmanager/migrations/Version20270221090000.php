<?php

/**
 * Gives the hidden Global profile (the server-owned role npc_defaults row) the ID 1 and records the legacy fallback profile.
 *
 * Before, a fresh install had the hidden row at ID 2, and an existing install
 * read the profile named by config.inc.php's default_profile_id (1, "Default")
 * for every NPC without a profile until the settings migration is applied.
 * That profile is now called the legacy fallback, and runtime code reads its
 * ID from the reserved row ConfigManager::LEGACY_FALLBACK_KEY written here,
 * never from config.inc.php.
 *
 * - ID 1 free (fresh install): the hidden row moves to 1.
 * - ID 1 an ordinary profile that no NPC or profile rule is assigned:
 *   that row moves, unchanged, to the next free ID; every stored reference
 *   to it (the settings migration's kept compatibility field on NPCs and in
 *   save copies, save copies' profile_id, narrator settings and the follower
 *   profile setting) follows it; then the hidden row moves to 1.
 * - ID 1 assigned to NPCs or profile rules: nothing moves (renumbering
 *   assignments is left to the owner) and the hidden row keeps its ID.
 *
 * The legacy fallback profile is renamed from "Default" to "Legacy fallback"
 * (a profile its owner renamed keeps its name) and the hidden row is labelled
 * Global. Every NPC resolves exactly the same values and connectors as
 * before: the same rows are read, only under other IDs. Running it again
 * changes nothing once the record exists; down() moves everything back.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Chim\Managers\ConfigManager\ConfigManager;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

// Not final: Version20270221092000 runs it again where another migration used this number first.
class Version20270221090000 extends AbstractMigration
{
    private const ROLE = 'npc_defaults';
    private const GLOBAL_LABEL = 'Global';
    private const OLD_LEGACY_LABEL = 'Default';
    private const LEGACY_LABEL = 'Legacy fallback';
    private const TRIGGER = 'core_profiles_settings_role_immutable';
    private const COMPAT = ConfigManager::COMPAT_PROFILE_FIELD;
    // Save copies of NPC rows: a load restores their profile_id and metadata.
    private const STATE_TABLES = ['core_npc_history', 'core_npc_runtime_history', 'core_npc_runtime'];
    private const NARRATOR_TABLES = ['core_narrator_definition', 'core_narrator_authored'];

    /** Describes the migration in the status list. */
    public function getDescription(): string
    {
        return 'Give the hidden Global profile ID 1 and record the legacy fallback profile';
    }

    /** Moves the rows as described above, then writes the record. */
    public function up(Schema $schema): void
    {
        $this->lockTables();
        if ($this->connection->fetchOne('SELECT 1 FROM core_config_setting WHERE config_key = ?', [ConfigManager::LEGACY_FALLBACK_KEY]) !== false) {
            $this->write('The hidden Global profile ID is already recorded; nothing to do.');
            return;
        }
        $global = $this->connection->fetchAssociative('SELECT id, label FROM core_profiles WHERE settings_role = ?', [self::ROLE]);
        $this->abortIf($global === false, 'The hidden Global profile row (migration Version20261125120000) is missing.');
        $globalId = (int) $global['id'];
        $configured = ConfigManager::defaultProfileId();
        $legacy = $this->ordinaryLabel($configured) === null ? null : $configured;
        $movedTo = null;

        if ($globalId !== ConfigManager::GLOBAL_PROFILE_ID) {
            $first = $this->ordinaryLabel(ConfigManager::GLOBAL_PROFILE_ID);
            $assigned = $first !== null && $this->assigned(ConfigManager::GLOBAL_PROFILE_ID);
            $this->abortIf($this->assigned($globalId), "NPCs or profile rules are assigned the hidden Global profile #{$globalId}; unassign them first.");
            if ($assigned) {
                $this->warnIf(true, 'Profile #1 is assigned to NPCs or profile rules, so it keeps its ID and the hidden Global profile keeps #'
                    . $globalId . '. To give Global ID 1 later, assign those NPCs and rules another profile, then undo and redo this migration.');
            } else {
                if ($first !== null) {
                    $movedTo = $this->freeId();
                    $this->addSql('UPDATE core_profiles SET id = :to WHERE id = :from', ['to' => $movedTo, 'from' => ConfigManager::GLOBAL_PROFILE_ID]);
                    $this->repoint(ConfigManager::GLOBAL_PROFILE_ID, $movedTo);
                    $legacy = $legacy === ConfigManager::GLOBAL_PROFILE_ID ? $movedTo : $legacy;
                    $this->write("Profile #1 \"{$first}\" moved to #{$movedTo}.");
                }
                $this->moveGlobal($globalId, ConfigManager::GLOBAL_PROFILE_ID);
            }
        }

        $legacyLabel = $legacy === null ? null : $this->ordinaryLabel($legacy === $movedTo ? ConfigManager::GLOBAL_PROFILE_ID : $legacy);
        $renamed = $legacyLabel === self::OLD_LEGACY_LABEL;
        if ($renamed) {
            $this->addSql('UPDATE core_profiles SET label = :label WHERE id = :id', ['label' => self::LEGACY_LABEL, 'id' => $legacy]);
        }
        $this->addSql('UPDATE core_profiles SET label = :label WHERE settings_role = :role', ['label' => self::GLOBAL_LABEL, 'role' => self::ROLE]);
        $sequence = $this->connection->fetchOne("SELECT pg_get_serial_sequence('core_profiles', 'id')");
        if (is_string($sequence) && $sequence !== '') {
            $this->addSql(
                'SELECT setval(CAST(:sequence AS regclass), GREATEST((SELECT MAX(id) FROM core_profiles), '
                . 'COALESCE(pg_sequence_last_value(CAST(:sequence AS regclass)), 1)))',
                ['sequence' => $sequence]
            );
        }
        $record = ['profile_id' => $legacy, 'global_previous_id' => $globalId, 'global_previous_label' => $global['label'],
            'profile_1_moved_to' => $movedTo, 'legacy_renamed' => $renamed];
        $this->addSql(
            'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (:key, CAST(:value AS jsonb), now())',
            ['key' => ConfigManager::LEGACY_FALLBACK_KEY, 'value' => json_encode($record, JSON_THROW_ON_ERROR)]
        );
    }

    /** Moves the rows back to the IDs and labels the record names, then removes it. */
    public function down(Schema $schema): void
    {
        $this->lockTables();
        $stored = $this->connection->fetchOne('SELECT config_value FROM core_config_setting WHERE config_key = ?', [ConfigManager::LEGACY_FALLBACK_KEY]);
        if ($stored === false) {
            $this->write('No hidden Global profile record; nothing to undo.');
            return;
        }
        $record = json_decode((string) $stored, true, 512, JSON_THROW_ON_ERROR);
        $globalId = (int) $this->connection->fetchOne('SELECT id FROM core_profiles WHERE settings_role = ?', [self::ROLE]);
        $previousId = (int) $record['global_previous_id'];
        $movedTo = is_int($record['profile_1_moved_to'] ?? null) ? $record['profile_1_moved_to'] : null;
        if ($globalId !== $previousId) {
            $this->abortIf($this->connection->fetchOne('SELECT 1 FROM core_profiles WHERE id = ?', [$previousId]) !== false,
                "Profile #{$previousId} exists, so the hidden Global profile cannot move back to that ID.");
            $this->abortIf($movedTo !== null && $this->assigned($movedTo),
                "NPCs or profile rules are assigned profile #{$movedTo}; it can only move back to #1 once they are assigned another profile.");
            $this->moveGlobal($globalId, $previousId);
            if ($movedTo !== null && $this->connection->fetchOne('SELECT 1 FROM core_profiles WHERE id = ?', [$movedTo]) !== false) {
                $this->addSql('UPDATE core_profiles SET id = :to WHERE id = :from', ['to' => ConfigManager::GLOBAL_PROFILE_ID, 'from' => $movedTo]);
                $this->repoint($movedTo, ConfigManager::GLOBAL_PROFILE_ID);
            }
        }
        $legacy = is_int($record['profile_id'] ?? null) ? $record['profile_id'] : null;
        if ($legacy !== null && ($record['legacy_renamed'] ?? false) === true) {
            $this->addSql('UPDATE core_profiles SET label = :old WHERE id = :id AND label = :label',
                ['old' => self::OLD_LEGACY_LABEL, 'label' => self::LEGACY_LABEL, 'id' => $legacy === $movedTo ? ConfigManager::GLOBAL_PROFILE_ID : $legacy]);
        }
        $this->addSql('UPDATE core_profiles SET label = :old WHERE settings_role = :role AND label = :label',
            ['old' => (string) $record['global_previous_label'], 'label' => self::GLOBAL_LABEL, 'role' => self::ROLE]);
        $this->addSql('DELETE FROM core_config_setting WHERE config_key = :key', ['key' => ConfigManager::LEGACY_FALLBACK_KEY]);
    }

    /** Locks every table that names a profile ID against writes until the migration commits. */
    private function lockTables(): void
    {
        $tables = array_values(array_filter(['core_config_setting', 'core_profiles', 'core_npc', 'core_npc_profile_rule', ...self::STATE_TABLES, ...self::NARRATOR_TABLES],
            $this->tableExists(...)));
        $this->connection->executeStatement('LOCK TABLE ' . implode(', ', $tables) . ' IN EXCLUSIVE MODE');
    }

    private function tableExists(string $table): bool
    {
        return $this->connection->fetchOne('SELECT CAST(to_regclass(?) AS text)', ["public.{$table}"]) !== null;
    }

    /** The label of the ordinary profile with this ID, or null when there is none. */
    private function ordinaryLabel(int $id): ?string
    {
        $label = $this->connection->fetchOne('SELECT label FROM core_profiles WHERE id = ? AND settings_role IS NULL', [$id]);

        return $label === false ? null : (string) $label;
    }

    /** Says whether an NPC or a profile rule (the foreign keys to core_profiles) names this profile. */
    private function assigned(int $id): bool
    {
        return $this->connection->fetchOne(
            'SELECT 1 FROM core_npc WHERE profile_id = :id UNION ALL SELECT 1 FROM core_npc_profile_rule WHERE profile_id = :id LIMIT 1', ['id' => $id]
        ) !== false;
    }

    /** Moves the hidden row's ID past the trigger that otherwise keeps it fixed. */
    private function moveGlobal(int $from, int $to): void
    {
        $this->addSql('ALTER TABLE core_profiles DISABLE TRIGGER ' . self::TRIGGER);
        $this->addSql('UPDATE core_profiles SET id = :to WHERE id = :from AND settings_role = :role', ['to' => $to, 'from' => $from, 'role' => self::ROLE]);
        $this->addSql('ALTER TABLE core_profiles ENABLE TRIGGER ' . self::TRIGGER);
    }

    /**
     * Returns an ID above every profile ID stored or referenced and above the sequence, so no dangling reference gains a meaning.
     */
    private function freeId(): int
    {
        $parts = ['(SELECT MAX(id) FROM core_profiles)', "(SELECT MAX(" . self::idIn("metadata->'" . self::COMPAT . "'->'profile_id'") . ') FROM core_npc)'];
        foreach (self::STATE_TABLES as $table) {
            if ($this->tableExists($table)) {
                $parts[] = "(SELECT GREATEST(MAX(" . self::idIn("state->'profile_id'") . '), MAX('
                    . self::idIn("state->'metadata'->'" . self::COMPAT . "'->'profile_id'") . ")) FROM {$table})";
            }
        }
        foreach (self::NARRATOR_TABLES as $table) {
            if ($this->tableExists($table)) {
                $parts[] = '(SELECT MAX(' . self::idIn("settings->'profile_id'") . ") FROM {$table})";
            }
        }
        $sequence = $this->connection->fetchOne("SELECT pg_get_serial_sequence('core_profiles', 'id')");
        if (is_string($sequence) && $sequence !== '') {
            $parts[] = 'COALESCE(pg_sequence_last_value(CAST(' . $this->connection->quote($sequence) . ' AS regclass)), 0)';
        }

        return (int) $this->connection->fetchOne('SELECT GREATEST(' . implode(', ', array_map(static fn (string $sql): string => "COALESCE({$sql}, 0)", $parts)) . ') + 1');
    }

    /**
     * Points every stored reference to profile $from at $to: kept compatibility fields, save copies, narrators and the follower profile.
     *
     * A save copy's state_hash is recomputed only where it was md5 of its state, as a save writes it.
     */
    private function repoint(int $from, int $to): void
    {
        $ids = ['from' => $from, 'to' => $to];
        $compat = "'{" . self::COMPAT . ",profile_id}'";
        $this->addSql("UPDATE core_npc SET metadata = jsonb_set(metadata, {$compat}, to_jsonb(CAST(:to AS integer))) "
            . "WHERE metadata->'" . self::COMPAT . "'->'profile_id' = to_jsonb(CAST(:from AS integer))", $ids);
        foreach (self::STATE_TABLES as $table) {
            if (!$this->tableExists($table)) {
                continue;
            }
            foreach (["'{profile_id}'" => "state->'profile_id'", "'{metadata," . self::COMPAT . ",profile_id}'" => "state->'metadata'->'" . self::COMPAT . "'->'profile_id'"]
                as $path => $value) {
                $next = "jsonb_set(state, {$path}, to_jsonb(CAST(:to AS integer)))";
                $this->addSql("UPDATE {$table} SET state = {$next}, state_hash = CASE WHEN state_hash = md5(state::text) THEN md5({$next}::text) ELSE state_hash END "
                    . "WHERE {$value} = to_jsonb(CAST(:from AS integer))", $ids);
            }
        }
        foreach (self::NARRATOR_TABLES as $table) {
            if ($this->tableExists($table)) {
                $this->addSql("UPDATE {$table} SET settings = jsonb_set(settings, '{profile_id}', to_jsonb(CAST(:to AS integer))) "
                    . "WHERE settings->'profile_id' = to_jsonb(CAST(:from AS integer))", $ids);
            }
        }
        $this->addSql('UPDATE core_config_setting SET config_value = to_jsonb(CAST(:to AS integer)) '
            . 'WHERE config_key = :key AND config_value = to_jsonb(CAST(:from AS integer))', $ids + ['key' => ConfigManager::FOLLOWER_PROFILE_ID]);
    }

    /** SQL of a JSON value as a profile ID: a whole number from 1 to 2147483646, else NULL. */
    private static function idIn(string $json): string
    {
        return "CASE WHEN jsonb_typeof({$json}) = 'number' AND ({$json})::text ~ '^[0-9]{1,10}$' "
            . "AND ({$json})::text::bigint BETWEEN 1 AND 2147483646 THEN ({$json})::text::bigint END";
    }
}
