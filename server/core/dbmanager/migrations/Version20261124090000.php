<?php

/**
 * Adds core_npc_activation_pref: the player's activation choice for a placed actor, per playthrough.
 *
 * A row is one authored override for one placed reference, named by its
 * canonical originating plugin and its FormID local to that plugin; "always"
 * enables the actor even where the game's defaults would skip it, and
 * "excluded" keeps it out of registration and physical dialogue. Automatic
 * has no row. Runtime (FF) actors have no plugin and are never stored. Unlike
 * the NPC states, saves and loads never copy or rewind these rows, so loading
 * an earlier save keeps the latest choice; switching playthroughs keeps each
 * playthrough's own rows. No actor link, NPC activation or other state lives
 * here.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261124090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_npc_activation_pref for per-playthrough Always and Excluded NPC choices';
    }

    /**
     * Creates the table; running it again changes nothing.
     */
    public function up(Schema $schema): void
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

    /**
     * Drops the table, but only while it is empty.
     *
     * Every row is a choice the player made, so a rollback that would drop one
     * is refused; reset those NPCs to Automatic first. The lock keeps a choice
     * from being written until the table is gone.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF to_regclass('core_npc_activation_pref') IS NOT NULL THEN "
            . 'LOCK TABLE core_npc_activation_pref IN SHARE ROW EXCLUSIVE MODE; '
            . 'IF EXISTS (SELECT 1 FROM core_npc_activation_pref) THEN '
            . "RAISE EXCEPTION 'NPC activation choices are stored; reset them to Automatic before rolling back'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('DROP TABLE IF EXISTS core_npc_activation_pref');
    }
}
