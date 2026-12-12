<?php

/**
 * Replaces the four fixed chat modes with a list the user names: core_chat_mode.
 *
 * Each row is one chat mode: a stable key (what llm.conversation_mode stores), a name, the LLM connector its NPC
 * replies use, an order, an icon and a colour, and whether Rotate may pick it. The "standard" row is Standard: it
 * cannot be deleted and every other mode falls back to it. At most 8 modes exist, and "rotate" is never a key,
 * because llm.conversation_mode uses it for rotating between modes.
 *
 * The rows start as Standard and Powerful, with the connectors dialogue.connector.standard and .powerful held. The
 * old per-mode Global keys and their ownership flags are removed, the retired per-profile chat slots are cleared, and
 * a stored mode that no longer exists falls back to Standard. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Chat modes become a named list (core_chat_mode), starting as Standard and Powerful';
    }

    /**
     * Creates core_chat_mode with its rules, seeds Standard and Powerful, and removes the fixed mode settings.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_chat_mode (
                id SERIAL PRIMARY KEY,
                mode_key TEXT NOT NULL UNIQUE,
                name TEXT NOT NULL,
                connector_id INTEGER NULL REFERENCES core_llm_connector (id) ON DELETE SET NULL,
                position INTEGER NOT NULL DEFAULT 0,
                icon TEXT NOT NULL DEFAULT 'chat',
                color TEXT NOT NULL DEFAULT '',
                in_rotation BOOLEAN NOT NULL DEFAULT TRUE,
                is_standard BOOLEAN NOT NULL DEFAULT FALSE,
                CONSTRAINT core_chat_mode_key CHECK (mode_key ~ '^[a-z][a-z0-9_]{0,31}$' AND mode_key <> 'rotate'),
                CONSTRAINT core_chat_mode_name CHECK (length(btrim(name)) BETWEEN 1 AND 40),
                CONSTRAINT core_chat_mode_icon CHECK (icon ~ '^[a-z][a-z0-9-]{0,31}$'),
                CONSTRAINT core_chat_mode_color CHECK (color = '' OR color ~ '^#[0-9a-fA-F]{6}$'),
                CONSTRAINT core_chat_mode_standard CHECK (is_standard = (mode_key = 'standard'))
            )
            SQL);
        // Standard cannot be deleted, and no more than 8 modes exist, whoever writes the table.
        $this->addSql(<<<'SQL'
            CREATE OR REPLACE FUNCTION core_chat_mode_guard() RETURNS trigger LANGUAGE plpgsql AS $guard$
            BEGIN
                IF TG_OP = 'DELETE' THEN
                    IF OLD.is_standard THEN
                        RAISE EXCEPTION 'Standard cannot be deleted' USING ERRCODE = 'check_violation';
                    END IF;
                    RETURN OLD;
                END IF;
                IF (SELECT count(*) FROM core_chat_mode) >= 8 THEN
                    RAISE EXCEPTION 'At most 8 chat modes' USING ERRCODE = 'check_violation';
                END IF;
                RETURN NEW;
            END
            $guard$
            SQL);
        $this->addSql('DROP TRIGGER IF EXISTS core_chat_mode_guard_delete ON core_chat_mode');
        $this->addSql('CREATE TRIGGER core_chat_mode_guard_delete BEFORE DELETE ON core_chat_mode FOR EACH ROW EXECUTE FUNCTION core_chat_mode_guard()');
        $this->addSql('DROP TRIGGER IF EXISTS core_chat_mode_guard_insert ON core_chat_mode');
        $this->addSql('CREATE TRIGGER core_chat_mode_guard_insert BEFORE INSERT ON core_chat_mode FOR EACH ROW EXECUTE FUNCTION core_chat_mode_guard()');

        // Standard and Powerful, with the Global connectors the seed chose for them (none when unset or missing).
        foreach ([['standard', 'Standard', 0, 'chat', true], ['powerful', 'Powerful', 1, 'shield', false]] as [$key, $name, $position, $icon, $standard]) {
            $this->addSql(
                'INSERT INTO core_chat_mode (mode_key, name, connector_id, position, icon, is_standard) '
                . "SELECT :key, :name, (SELECT c.id FROM core_llm_connector c, core_config_setting s WHERE s.config_key = 'dialogue.connector.' || :key "
                . "AND jsonb_typeof(s.config_value) = 'number' AND c.id = (s.config_value #>> '{}')::int), :position, :icon, "
                . ($standard ? 'TRUE' : 'FALSE') . ' WHERE NOT EXISTS (SELECT 1 FROM core_chat_mode WHERE mode_key = :key)',
                ['key' => $key, 'name' => $name, 'position' => $position, 'icon' => $icon]
            );
        }
        $this->addSql(
            "DELETE FROM core_config_setting WHERE config_key IN ('dialogue.connector.standard', 'dialogue.connector.fast', "
            . "'dialogue.connector.powerful', 'dialogue.connector.experimental') OR config_key LIKE 'internal.dialogue.selected.%'"
        );
        $this->addSql(
            "DELETE FROM core_config_setting WHERE config_key = 'llm.conversation_mode' AND NOT (jsonb_typeof(config_value) = 'string' "
            . "AND (config_value #>> '{}' = 'rotate' OR config_value #>> '{}' IN (SELECT mode_key FROM core_chat_mode)))"
        );
        // The old per-profile chat slots are retired; clearing them stops a stale slot from blocking a connector's deletion.
        $this->addSql(
            'UPDATE core_profiles SET llm_primary_id = NULL, llm_secondary_id = NULL, llm_tertiary_id = NULL, llm_quaternary_id = NULL '
            . 'WHERE llm_primary_id IS NOT NULL OR llm_secondary_id IS NOT NULL OR llm_tertiary_id IS NOT NULL OR llm_quaternary_id IS NOT NULL'
        );
    }

    /**
     * Refuses: the fixed mode settings it removed are not kept.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Chat modes moved to core_chat_mode; restore a backup to go back.');
    }
}
