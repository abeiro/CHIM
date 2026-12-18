<?php

/**
 * Lets plugin SQL (role chim_plugins) write the extension points of two core tables, and nothing else of them.
 *
 * 1. core_npc.plugins_data: column-level UPDATE. A trigger lets the role change only the key of the plugin whose SQL
 *    is running (chim.plugin_id, set by PluginDataDAO::asPlugin()); other keys, and every other column, stay as they were.
 * 2. core_oghma_custom: a plugin_id owner column, filled for the rows plugins' "content.lore" already made. Row-level
 *    security lets the role read every row but insert, change and delete only rows whose plugin_id is its own,
 *    stored as source import with the kind the catalog gives the topic. It may change only the four authored
 *    columns and updated_at. The table owner (the login) is not subject to row-level security, and the
 *    core_oghma_custom_core policy keeps every other role as before.
 *
 * The grants are made when chim_plugins exists and the login may grant them; PluginDataDAO's role setup makes them
 * again on every Scan, so a role created later gets them too. Running it again changes nothing. down() takes it all
 * back and drops the column.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270224090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Let plugin SQL write its own NPC plugins_data key and its own Oghma rows';
    }

    /**
     * Adds the owner column, the policies and the trigger, then grants the role its columns.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_oghma_custom ADD COLUMN IF NOT EXISTS plugin_id TEXT NULL');
        $this->addSql(
            "UPDATE core_oghma_custom SET plugin_id = provenance ->> 'plugin' WHERE plugin_id IS NULL AND source = 'import' "
            . "AND jsonb_typeof(provenance -> 'plugin') = 'string' AND provenance ->> 'plugin' <> ''"
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_oghma_custom_plugin_idx ON core_oghma_custom (plugin_id)');
        $this->addSql('ALTER TABLE core_oghma_custom ENABLE ROW LEVEL SECURITY');
        $this->addSql('DROP POLICY IF EXISTS core_oghma_custom_core ON core_oghma_custom');
        $this->addSql(
            "CREATE POLICY core_oghma_custom_core ON core_oghma_custom USING (current_user <> 'chim_plugins') "
            . "WITH CHECK (current_user <> 'chim_plugins')"
        );
        $this->addSql('DROP POLICY IF EXISTS core_oghma_custom_plugin_read ON core_oghma_custom');
        $this->addSql("CREATE POLICY core_oghma_custom_plugin_read ON core_oghma_custom FOR SELECT USING (current_user = 'chim_plugins')");
        $this->addSql('DROP POLICY IF EXISTS core_oghma_custom_plugin_own ON core_oghma_custom');
        $this->addSql(
            'CREATE POLICY core_oghma_custom_plugin_own ON core_oghma_custom '
            . "USING (current_user = 'chim_plugins' AND plugin_id = NULLIF(current_setting('chim.plugin_id', true), '')) "
            . "WITH CHECK (current_user = 'chim_plugins' AND plugin_id = NULLIF(current_setting('chim.plugin_id', true), '') "
            . "AND source = 'import' AND kind = CASE WHEN EXISTS (SELECT 1 FROM core_oghma_article a "
            . "WHERE a.topic = core_oghma_custom.topic) THEN 'addition' ELSE 'custom_only' END)"
        );

        $this->addSql(<<<'SQL'
            CREATE OR REPLACE FUNCTION core_npc_plugins_data_guard() RETURNS trigger LANGUAGE plpgsql AS $$
            DECLARE
                plugin text := NULLIF(current_setting('chim.plugin_id', true), '');
                old_data jsonb := CASE WHEN jsonb_typeof(OLD.plugins_data) = 'object' THEN OLD.plugins_data ELSE '{}'::jsonb END;
                new_data jsonb := CASE WHEN NEW.plugins_data IS NULL THEN '{}'::jsonb
                    WHEN jsonb_typeof(NEW.plugins_data) = 'object' THEN NEW.plugins_data END;
            BEGIN
                IF plugin IS NULL OR new_data IS NULL OR (old_data - plugin) IS DISTINCT FROM (new_data - plugin) THEN
                    RAISE EXCEPTION 'plugin SQL may change only its own key (%) of core_npc.plugins_data', COALESCE(plugin, 'none')
                        USING ERRCODE = 'insufficient_privilege';
                END IF;
                RETURN NEW;
            END
            $$
            SQL);
        $this->addSql('DROP TRIGGER IF EXISTS core_npc_plugins_data_guard ON core_npc');
        $this->addSql(
            'CREATE TRIGGER core_npc_plugins_data_guard BEFORE UPDATE OF plugins_data ON core_npc FOR EACH ROW '
            . "WHEN (current_user = 'chim_plugins') EXECUTE FUNCTION core_npc_plugins_data_guard()"
        );

        $this->addSql(<<<'SQL'
            DO $$
            BEGIN
                IF to_regrole('chim_plugins') IS NULL THEN
                    RAISE NOTICE 'Role chim_plugins does not exist; Scan on Server Plugins grants its columns once it does.';
                    RETURN;
                END IF;
                GRANT UPDATE (plugins_data) ON core_npc TO chim_plugins;
                GRANT INSERT (topic, kind, source, plugin_id, basic_text, basic_tags, advanced_text, advanced_tags, created_at, updated_at),
                    UPDATE (basic_text, basic_tags, advanced_text, advanced_tags, updated_at), DELETE
                    ON core_oghma_custom TO chim_plugins;
            EXCEPTION WHEN insufficient_privilege THEN
                RAISE NOTICE 'Could not grant chim_plugins its core columns: %', SQLERRM;
            END
            $$
            SQL);
    }

    /**
     * Revokes the grants, drops the trigger and the policies, and drops the owner column.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            DO $$
            BEGIN
                IF to_regrole('chim_plugins') IS NOT NULL THEN
                    REVOKE UPDATE (plugins_data) ON core_npc FROM chim_plugins;
                    REVOKE INSERT (topic, kind, source, plugin_id, basic_text, basic_tags, advanced_text, advanced_tags, created_at, updated_at),
                        UPDATE (basic_text, basic_tags, advanced_text, advanced_tags, updated_at), DELETE
                        ON core_oghma_custom FROM chim_plugins;
                END IF;
            END
            $$
            SQL);
        $this->addSql('DROP TRIGGER IF EXISTS core_npc_plugins_data_guard ON core_npc');
        $this->addSql('DROP FUNCTION IF EXISTS core_npc_plugins_data_guard()');
        $this->addSql('DROP POLICY IF EXISTS core_oghma_custom_plugin_own ON core_oghma_custom');
        $this->addSql('DROP POLICY IF EXISTS core_oghma_custom_plugin_read ON core_oghma_custom');
        $this->addSql('DROP POLICY IF EXISTS core_oghma_custom_core ON core_oghma_custom');
        $this->addSql('ALTER TABLE core_oghma_custom DISABLE ROW LEVEL SECURITY');
        $this->addSql('DROP INDEX IF EXISTS core_oghma_custom_plugin_idx');
        $this->addSql('ALTER TABLE core_oghma_custom DROP COLUMN IF EXISTS plugin_id');
    }
}
