<?php

/**
 * Marks saved NPC scripts and triggers a plugin shipped ("content.scripts" and "content.triggers", plugin API 2.1).
 *
 * plugin_id names the plugin that added the row, or NULL for the assistant's own. plugin_hidden is true while the
 * plugin is disabled, so enabling it again brings the row back as it was. A trigger also keeps plugin_key, which names
 * the entry of the plugin's file it came from, so each playthrough holds one copy of it. A plugin trigger the player
 * removed keeps its row with status 'off', so the plugin does not add it again. Existing rows keep NULL and false.
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270216150000 extends AbstractMigration
{
    /** Names the change in server status. */
    public function getDescription(): string
    {
        return 'Add the plugin owner to saved NPC scripts and their triggers';
    }

    /** Adds the columns, the 'off' status and a unique index for each playthrough's copy of a plugin trigger. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_script_def ADD COLUMN IF NOT EXISTS plugin_id TEXT DEFAULT NULL');
        $this->addSql('ALTER TABLE core_npc_script_def ADD COLUMN IF NOT EXISTS plugin_hidden BOOLEAN NOT NULL DEFAULT false');
        $this->addSql('ALTER TABLE core_npc_script_trigger ADD COLUMN IF NOT EXISTS plugin_id TEXT DEFAULT NULL');
        $this->addSql('ALTER TABLE core_npc_script_trigger ADD COLUMN IF NOT EXISTS plugin_key TEXT DEFAULT NULL');
        $this->addSql('ALTER TABLE core_npc_script_trigger ADD COLUMN IF NOT EXISTS plugin_hidden BOOLEAN NOT NULL DEFAULT false');
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP CONSTRAINT IF EXISTS core_npc_script_trigger_status_check');
        $this->addSql("ALTER TABLE core_npc_script_trigger ADD CONSTRAINT core_npc_script_trigger_status_check CHECK (status IN ('active', 'spent', 'off'))");
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_script_def_plugin ON core_npc_script_def (plugin_id) WHERE plugin_id IS NOT NULL');
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_npc_script_trigger_plugin ON core_npc_script_trigger (playthrough_id, plugin_id, plugin_key) '
            . 'WHERE plugin_id IS NOT NULL');
    }

    /** Drops the marker; plugin rows stay as ordinary ones and switched-off triggers become spent. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_npc_script_trigger_plugin');
        $this->addSql('DROP INDEX IF EXISTS core_npc_script_def_plugin');
        $this->addSql("UPDATE core_npc_script_trigger SET status = 'spent' WHERE status = 'off'");
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP CONSTRAINT IF EXISTS core_npc_script_trigger_status_check');
        $this->addSql("ALTER TABLE core_npc_script_trigger ADD CONSTRAINT core_npc_script_trigger_status_check CHECK (status IN ('active', 'spent'))");
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP COLUMN IF EXISTS plugin_hidden');
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP COLUMN IF EXISTS plugin_key');
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP COLUMN IF EXISTS plugin_id');
        $this->addSql('ALTER TABLE core_npc_script_def DROP COLUMN IF EXISTS plugin_hidden');
        $this->addSql('ALTER TABLE core_npc_script_def DROP COLUMN IF EXISTS plugin_id');
    }
}
