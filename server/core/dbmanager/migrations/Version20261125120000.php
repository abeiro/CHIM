<?php

/** Adds the server-owned NPC defaults profile: an empty core_profiles row (NULL prompt, no metadata) with the immutable role npc_defaults. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Chevo\Managers\ConfigManager\ConfigManager;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_profiles.settings_role and the empty NPC defaults profile (role npc_defaults)';
    }

    /**
     * Adds the nullable role column, its checks and unique partial index, and one empty row with the role.
     *
     * No existing row changes. The row's ID is one above every profile ID in
     * use or referenced (profiles, NPCs and their kept compatibility field,
     * save copies, profile rules, narrator definitions, the settings
     * migration record and the configured default_profile_id) and above the
     * sequence's last value, so it never takes the ID of a missing configured
     * default or of a dangling reference, even when fixtures were inserted
     * with explicit IDs. The sequence is then moved to at least that ID, never
     * back, so later profiles get IDs after it. Being empty, the row changes
     * no effective value: every level below it (Global, the default) still
     * decides until a setting is saved on it.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_profiles ADD COLUMN settings_role TEXT DEFAULT NULL');
        $this->addSql(
            "ALTER TABLE core_profiles ADD CONSTRAINT core_profiles_settings_role_check CHECK (settings_role IS NULL OR settings_role = 'npc_defaults')"
        );
        // The defaults row holds settings only: no connector, so no connector reference can point at it.
        $this->addSql(
            'ALTER TABLE core_profiles ADD CONSTRAINT core_profiles_settings_role_hollow CHECK (settings_role IS NULL OR ('
            . 'tts_connector_id IS NULL AND itt_connector_id IS NULL AND llm_primary_id IS NULL AND llm_secondary_id IS NULL '
            . 'AND llm_tertiary_id IS NULL AND llm_quaternary_id IS NULL AND llm_formatter_id IS NULL AND llm_fallback_id IS NULL '
            . 'AND diary_connector_id IS NULL))'
        );
        $this->addSql('CREATE UNIQUE INDEX core_profiles_settings_role_uidx ON core_profiles (settings_role) WHERE settings_role IS NOT NULL');
        // A role is never added, changed or removed after this migration, and its row's ID never changes and the row is
        // never deleted. Rows without a role keep their prior behaviour, ID changes included.
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_profiles_refuse_role_change() RETURNS trigger LANGUAGE plpgsql AS $$ BEGIN '
            . "IF TG_OP = 'DELETE' THEN "
            . "IF OLD.settings_role IS NOT NULL THEN RAISE EXCEPTION 'The % profile cannot be deleted.', OLD.settings_role; END IF; RETURN OLD; END IF; "
            . 'IF NEW.settings_role IS DISTINCT FROM OLD.settings_role '
            . 'OR (OLD.settings_role IS NOT NULL AND NEW.id IS DISTINCT FROM OLD.id) THEN '
            . "RAISE EXCEPTION 'A profile settings role and its ID cannot change.'; END IF; "
            . 'RETURN NEW; END $$'
        );
        $this->addSql(
            'CREATE TRIGGER core_profiles_settings_role_immutable BEFORE UPDATE OR DELETE ON core_profiles '
            . 'FOR EACH ROW EXECUTE FUNCTION core_profiles_refuse_role_change()'
        );

        $sequence = $this->connection->fetchOne("SELECT pg_get_serial_sequence('core_profiles', 'id')");
        $this->abortIf(!is_string($sequence) || $sequence === '', 'core_profiles.id has no sequence; the NPC defaults profile cannot be given an ID.');
        $references = ['(SELECT MAX(id) FROM core_profiles)', '(SELECT MAX(profile_id) FROM core_npc)',
            "(SELECT MAX(" . self::idIn("metadata->'" . ConfigManager::COMPAT_PROFILE_FIELD . "'->'profile_id'") . ') FROM core_npc)',
            '(SELECT MAX(' . self::idIn("config_value->'default_profile_id'") . ') FROM core_config_setting WHERE config_key = '
                . $this->connection->quote(ConfigManager::SETTINGS_MIGRATION_KEY) . ')',
            'CAST(:configured AS bigint)', 'COALESCE(pg_sequence_last_value(CAST(:sequence AS regclass)), 0)'];
        foreach ([
            'core_npc_profile_rule' => ['profile_id'],
            'core_npc_history' => [self::idIn("state->'profile_id'"), self::idIn("state->'metadata'->'" . ConfigManager::COMPAT_PROFILE_FIELD . "'->'profile_id'")],
            'core_narrator_definition' => [self::idIn("settings->'profile_id'")],
        ] as $table => $expressions) {
            if ($this->connection->fetchOne('SELECT to_regclass(?) IS NOT NULL', [$table])) {
                $references[] = '(SELECT GREATEST(' . implode(', ', array_map(static fn (string $sql): string => "MAX({$sql})", $expressions)) . ") FROM {$table})";
            }
        }
        $this->addSql(
            "INSERT INTO core_profiles (id, label, settings_role) SELECT next_id, 'NPC defaults', 'npc_defaults' FROM "
            . '(SELECT GREATEST(' . implode(', ', array_map(static fn (string $sql): string => "COALESCE({$sql}, 0)", $references)) . ') + 1 AS next_id) AS chosen',
            ['configured' => ConfigManager::defaultProfileId(), 'sequence' => $sequence]
        );
        $this->addSql(
            'SELECT setval(CAST(:sequence AS regclass), GREATEST((SELECT MAX(id) FROM core_profiles), '
            . 'COALESCE(pg_sequence_last_value(CAST(:sequence AS regclass)), 1)))',
            ['sequence' => $sequence]
        );
    }

    /**
     * Removes the defaults row and the role column, but refuses once the row holds anything or is referenced.
     *
     * Saved NPC defaults are user data that nothing else keeps; drop them only
     * by reverting each setting to Inherit and the prompt to null first (an
     * empty row has nothing to lose; a blank prompt counts as saved). NPC
     * (core_npc) and profile rule (core_npc_profile_rule) references are
     * refused too, so no NPC or rule is silently unassigned.
     *
     * The check runs as queued SQL after an ACCESS EXCLUSIVE lock, taken first
     * in the migration's transaction at the mode the drop needs, so no setting,
     * prompt or reference can be saved between the check and the deletion and
     * drop, and the lock never has to be upgraded. References are covered too:
     * core_npc and core_npc_profile_rule reference core_profiles by foreign
     * key, whose check must lock the profile row and so waits on this lock.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE public.core_profiles IN ACCESS EXCLUSIVE MODE');
        // A JSON null, {} or [] holds nothing; any other metadata is saved settings. Any saved prompt, blank included,
        // was written by the user; only NULL (as inserted) is nothing to lose.
        $this->addSql(
            'DO $$ DECLARE d core_profiles%ROWTYPE; BEGIN '
            . "SELECT * INTO d FROM core_profiles WHERE settings_role = 'npc_defaults'; "
            . 'IF FOUND THEN '
            . "IF d.metadata IS NOT NULL AND d.metadata NOT IN ('null'::jsonb, '{}'::jsonb, '[]'::jsonb) THEN "
            . "RAISE EXCEPTION 'The NPC defaults profile holds saved settings; set each one back to Inherit before undoing this migration.'; END IF; "
            . 'IF d.prompt IS NOT NULL THEN '
            . "RAISE EXCEPTION 'The NPC defaults profile holds a saved prompt; clear it to null before undoing this migration.'; END IF; "
            . 'IF EXISTS (SELECT 1 FROM core_npc WHERE profile_id = d.id) OR EXISTS (SELECT 1 FROM core_npc_profile_rule WHERE profile_id = d.id) THEN '
            . "RAISE EXCEPTION 'NPCs or profile rules name the NPC defaults profile; reassign them before undoing this migration.'; END IF; "
            . 'END IF; END $$'
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_profiles_settings_role_immutable ON core_profiles');
        $this->addSql('DROP FUNCTION IF EXISTS core_profiles_refuse_role_change()');
        $this->addSql("DELETE FROM core_profiles WHERE settings_role = 'npc_defaults'");
        $this->addSql('DROP INDEX IF EXISTS core_profiles_settings_role_uidx');
        $this->addSql('ALTER TABLE core_profiles DROP CONSTRAINT IF EXISTS core_profiles_settings_role_hollow');
        $this->addSql('ALTER TABLE core_profiles DROP CONSTRAINT IF EXISTS core_profiles_settings_role_check');
        $this->addSql('ALTER TABLE core_profiles DROP COLUMN settings_role');
    }

    /** SQL of a JSON value as a profile ID: a whole number from 1 to 2147483646 (room for one more), else NULL. */
    private static function idIn(string $json): string
    {
        return "CASE WHEN jsonb_typeof({$json}) = 'number' AND ({$json})::text ~ '^[0-9]{1,10}$' "
            . "AND ({$json})::text::bigint BETWEEN 1 AND 2147483646 THEN ({$json})::text::bigint END";
    }
}
