<?php

/**
 * Adds AI quest authoring storage: per-playthrough quests, their immutable revisions and explicit activations.
 *
 * core_ai_quest is one authored quest of one playthrough; its quest_id is a
 * server-assigned UUID and latest_revision is the newest saved revision.
 * core_ai_quest_definition keeps every saved revision insert-only: a trigger
 * refuses any UPDATE, so a revision never changes once written. character_ids
 * lists the distinct registered NPCs the revision's steps name, without a
 * foreign key, so deleting an NPC is never blocked; readers re-check the NPC
 * is still registered. core_ai_quest_activation holds at most one active
 * revision per quest per playthrough and refuses UPDATE as well, so an active
 * quest cannot be swapped to another revision. Activation only registers
 * eligibility: no game ACK is involved, and saves and loads never copy or
 * rewind these rows, so an activation survives loading an earlier save of the
 * same playthrough. Progress lives in the game co-save, not here. Deleting a
 * playthrough removes its quests.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261124121800 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_ai_quest, core_ai_quest_definition and core_ai_quest_activation for authored AI quests';
    }

    /**
     * Creates the tables and the triggers that keep revisions and activations immutable; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_ai_quest ('
            . 'quest_id UUID NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'latest_revision INT NOT NULL, create_request_id UUID NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_ai_quest_pkey PRIMARY KEY (quest_id), '
            . 'CONSTRAINT core_ai_quest_playthrough_quest UNIQUE (playthrough_id, quest_id), '
            . 'CONSTRAINT core_ai_quest_create_request UNIQUE (playthrough_id, create_request_id), '
            . 'CONSTRAINT core_ai_quest_latest_revision CHECK (latest_revision > 0), '
            . 'CONSTRAINT core_ai_quest_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_ai_quest_definition ('
            . 'playthrough_id UUID NOT NULL, '
            . 'quest_id UUID NOT NULL, '
            . 'revision INT NOT NULL, '
            . 'definition JSONB NOT NULL, '
            . 'character_ids INTEGER[] NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_ai_quest_definition_pkey PRIMARY KEY (playthrough_id, quest_id, revision), '
            . 'CONSTRAINT core_ai_quest_definition_revision CHECK (revision > 0), '
            . "CONSTRAINT core_ai_quest_definition_object CHECK (jsonb_typeof(definition) = 'object'), "
            . 'CONSTRAINT core_ai_quest_definition_characters CHECK ('
            . 'cardinality(character_ids) BETWEEN 1 AND 8 AND array_position(character_ids, NULL) IS NULL), '
            . 'CONSTRAINT core_ai_quest_definition_quest_fk FOREIGN KEY (playthrough_id, quest_id) '
            . 'REFERENCES core_ai_quest (playthrough_id, quest_id) ON DELETE CASCADE'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_ai_quest_activation ('
            . 'playthrough_id UUID NOT NULL, '
            . 'quest_id UUID NOT NULL, '
            . 'revision INT NOT NULL, '
            . 'activated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_ai_quest_activation_pkey PRIMARY KEY (playthrough_id, quest_id), '
            . 'CONSTRAINT core_ai_quest_activation_definition_fk FOREIGN KEY (playthrough_id, quest_id, revision) '
            . 'REFERENCES core_ai_quest_definition (playthrough_id, quest_id, revision) ON DELETE CASCADE'
            . ')'
        );

        // Revisions and activations are written once; only a cascade from their playthrough removes them.
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_ai_quest_refuse_update() RETURNS trigger LANGUAGE plpgsql AS $$ '
            . "BEGIN RAISE EXCEPTION '% rows are immutable', TG_TABLE_NAME USING ERRCODE = 'restrict_violation'; END $$"
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_ai_quest_definition_immutable ON core_ai_quest_definition');
        $this->addSql(
            'CREATE TRIGGER core_ai_quest_definition_immutable BEFORE UPDATE ON core_ai_quest_definition '
            . 'FOR EACH ROW EXECUTE FUNCTION core_ai_quest_refuse_update()'
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_ai_quest_activation_immutable ON core_ai_quest_activation');
        $this->addSql(
            'CREATE TRIGGER core_ai_quest_activation_immutable BEFORE UPDATE ON core_ai_quest_activation '
            . 'FOR EACH ROW EXECUTE FUNCTION core_ai_quest_refuse_update()'
        );
    }

    /**
     * Drops the tables, but only while no quest is stored.
     *
     * Every row is something the player authored, so a rollback that would
     * drop one is refused. The lock keeps a quest from being written until the
     * tables are gone.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF to_regclass('core_ai_quest') IS NOT NULL THEN "
            . 'LOCK TABLE core_ai_quest IN SHARE ROW EXCLUSIVE MODE; '
            . 'IF EXISTS (SELECT 1 FROM core_ai_quest) THEN '
            . "RAISE EXCEPTION 'Authored AI quests are stored; a rollback would discard them'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('DROP TABLE IF EXISTS core_ai_quest_activation');
        $this->addSql('DROP TABLE IF EXISTS core_ai_quest_definition');
        $this->addSql('DROP TABLE IF EXISTS core_ai_quest');
        $this->addSql('DROP FUNCTION IF EXISTS core_ai_quest_refuse_update()');
    }
}
