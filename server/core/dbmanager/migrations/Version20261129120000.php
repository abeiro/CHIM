<?php

/**
 * Removes core_npc_activation_pref: the per-playthrough Always and Excluded NPC choices are retired.
 * NPCs follow the plugin's [Npcs] policy again, so the stored choices no longer have a reader.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261129120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Drop core_npc_activation_pref; NPC activation choices are retired';
    }

    /**
     * Drops the table and the choices in it; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_npc_activation_pref');
    }

    /**
     * Creates the empty table again, as Version20261124090000 made it. The dropped choices are not restored.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_activation_pref ('
            . 'playthrough_id UUID NOT NULL, '
            . 'plugin TEXT NOT NULL, '
            . 'local_id TEXT NOT NULL, '
            . 'value TEXT NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_npc_activation_pref_pkey PRIMARY KEY (playthrough_id, plugin, local_id), '
            . "CONSTRAINT core_npc_activation_pref_value CHECK (value IN ('always', 'excluded')), "
            . "CONSTRAINT core_npc_activation_pref_plugin CHECK (plugin <> ''), "
            . "CONSTRAINT core_npc_activation_pref_local_id CHECK (local_id ~ '^[0-9A-F]{8}$'), "
            . 'CONSTRAINT core_npc_activation_pref_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
    }
}
