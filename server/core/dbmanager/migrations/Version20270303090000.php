<?php

/**
 * Lets plugins record more kinds of changes and appear in the edit audit.
 *
 * core_plugin_change gains the kinds npc (NPC name, voice, profile, lock, favourite, AI switch), setting_override
 * (a setting on one NPC or NPC profile), npc_profile (an NPC profile's columns), prompt (a prompt template addition)
 * and action (an action's overrides and offer rules), so uninstall can put them back. core_edit_audit accepts the
 * channel plugin for the event deletes and memory edits plugins make. Running this again changes nothing. Rollback
 * is refused: it would have to drop the change records and audit rows plugins wrote.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270303090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow more plugin change kinds and the plugin edit audit channel';
    }

    /**
     * Replaces both checks with wider ones under their usual names.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_plugin_change DROP CONSTRAINT IF EXISTS core_plugin_change_kind_check');
        $this->addSql("ALTER TABLE core_plugin_change ADD CONSTRAINT core_plugin_change_kind_check CHECK (kind IN "
            . "('profile', 'config', 'npc', 'setting_override', 'npc_profile', 'prompt', 'action'))");
        $this->addSql('ALTER TABLE core_edit_audit DROP CONSTRAINT IF EXISTS core_edit_audit_channel_check');
        $this->addSql("ALTER TABLE core_edit_audit ADD CONSTRAINT core_edit_audit_channel_check CHECK (channel IN ('web', 'game', 'mcp', 'plugin'))");
    }

    /**
     * Refuses rollback, which would have to delete what plugins recorded.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Plugin change records and audit rows would be lost.');
    }
}
