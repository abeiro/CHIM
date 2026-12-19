<?php

/**
 * Marks the saved NPC scripts a plugin made at run time through core()->automations().
 *
 * core_npc_script_def.plugin_runtime is true for them. PluginScripts::sync() deletes a plugin's script it no longer
 * ships in "content.scripts", but keeps these: they belong to the plugin until it deletes them or is uninstalled with
 * its data. Their triggers are told apart by a plugin_key that starts with "rt:", so no trigger column is needed.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270227100000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Mark NPC scripts a plugin saved at run time';
    }

    /**
     * Adds the marker column.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_script_def ADD COLUMN IF NOT EXISTS plugin_runtime BOOLEAN NOT NULL DEFAULT false');
    }

    /**
     * Drops the marker column; the next plugin sync then deletes the scripts it marked, as no longer shipped.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_script_def DROP COLUMN IF EXISTS plugin_runtime');
    }
}
