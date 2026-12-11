<?php

/**
 * Adds NPC persistent tasks: what an author assigns to one NPC in one playthrough, and its progress on the save timeline.
 *
 * core_npc_task holds the authored definition (a reminder text or a named
 * game location as destination) with its revision and whether the author
 * withdrew it. Like the player background and the activation choices, saves
 * and loads never copy or rewind it.
 *
 * core_npc_task_progress holds the explicit completion of a task. It is save
 * state: a load rewinds it to the loaded save. Each row takes a number from
 * core_npc_task_progress_seq, and core_npc_task_save_mark records, for every
 * save of a playthrough, the highest number that existed when the save was
 * recorded. A load deletes the rows above the mark of the loaded point, so
 * progress made after a save at the same game time is still rewound.
 *
 * Marks belong to their playthrough, not to core_save_point: a playthrough
 * switch empties core_save_point, but loading an earlier save of a
 * playthrough after switching back must still rewind its completions.
 * PlaythroughDAO bounds them itself (see saveRows()); only deleting the
 * playthrough removes them through the foreign key.
 *
 * Save points recorded before this migration get a mark of 0, which is exact:
 * no progress existed then.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261126100000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_npc_task, its save-scoped progress and the per-playthrough progress marks of saves';
    }

    /**
     * Creates the tables, the sequence and the marks of existing save points; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_task ('
            . 'task_id UUID NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'format_version SMALLINT NOT NULL DEFAULT 1, '
            . 'kind TEXT NOT NULL, '
            . 'reminder_text TEXT DEFAULT NULL, '
            . 'destination_plugin TEXT DEFAULT NULL, '
            . 'destination_baseid TEXT DEFAULT NULL, '
            . "authored_state TEXT NOT NULL DEFAULT 'assigned', "
            . 'revision BIGINT NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_npc_task_pkey PRIMARY KEY (task_id), '
            . 'CONSTRAINT core_npc_task_scope_key UNIQUE (task_id, playthrough_id), '
            . 'CONSTRAINT core_npc_task_format CHECK (format_version = 1), '
            . 'CONSTRAINT core_npc_task_character CHECK (character_id >= 1), '
            . 'CONSTRAINT core_npc_task_revision CHECK (revision >= 1), '
            . "CONSTRAINT core_npc_task_state CHECK (authored_state IN ('assigned', 'withdrawn')), "
            . 'CONSTRAINT core_npc_task_kind CHECK ('
            . "(kind = 'reminder' AND reminder_text IS NOT NULL AND char_length(reminder_text) BETWEEN 1 AND 500 "
            . 'AND destination_plugin IS NULL AND destination_baseid IS NULL) '
            . "OR (kind = 'destination' AND reminder_text IS NULL AND destination_plugin IS NOT NULL AND destination_plugin <> '' "
            . "AND destination_baseid IS NOT NULL AND destination_baseid <> '')), "
            . 'CONSTRAINT core_npc_task_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_npc_task_assigned_idx ON core_npc_task (playthrough_id, character_id) '
            . "WHERE authored_state = 'assigned'"
        );

        $this->addSql('CREATE SEQUENCE IF NOT EXISTS core_npc_task_progress_seq AS BIGINT');
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_task_progress ('
            . 'task_id UUID NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . "progress_seq BIGINT NOT NULL DEFAULT nextval('core_npc_task_progress_seq'), "
            . 'state TEXT NOT NULL, '
            . 'definition_revision BIGINT NOT NULL, '
            . 'marked_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_npc_task_progress_pkey PRIMARY KEY (task_id), '
            . 'CONSTRAINT core_npc_task_progress_seq_key UNIQUE (progress_seq), '
            . "CONSTRAINT core_npc_task_progress_state CHECK (state = 'completed'), "
            . 'CONSTRAINT core_npc_task_progress_seq_check CHECK (progress_seq >= 1), '
            . 'CONSTRAINT core_npc_task_progress_revision CHECK (definition_revision >= 1), '
            . 'CONSTRAINT core_npc_task_progress_task_fk FOREIGN KEY (task_id, playthrough_id) '
            . 'REFERENCES core_npc_task (task_id, playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('ALTER SEQUENCE core_npc_task_progress_seq OWNED BY core_npc_task_progress.progress_seq');
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_npc_task_progress_playthrough_idx ON core_npc_task_progress (playthrough_id, progress_seq)'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_task_save_mark ('
            . 'playthrough_id UUID NOT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'progress_watermark BIGINT NOT NULL, '
            . 'CONSTRAINT core_npc_task_save_mark_pkey PRIMARY KEY (playthrough_id, gamets), '
            . 'CONSTRAINT core_npc_task_save_mark_watermark CHECK (progress_watermark >= 0), '
            . 'CONSTRAINT core_npc_task_save_mark_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        // No task progress existed before this migration, so 0 is the exact mark of every older save point.
        $this->addSql(
            'INSERT INTO core_npc_task_save_mark (playthrough_id, gamets, progress_watermark) '
            . 'SELECT playthrough_id, gamets, 0 FROM core_save_point ON CONFLICT (playthrough_id, gamets) DO NOTHING'
        );
    }

    /**
     * Drops the tables, but only while no task is stored.
     *
     * Every task is something an author wrote, so a rollback that would drop
     * one is refused. The lock keeps a task from being assigned until the
     * tables are gone. Progress and marks have no meaning without tasks.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF to_regclass('core_npc_task') IS NOT NULL THEN "
            . 'LOCK TABLE core_npc_task IN SHARE ROW EXCLUSIVE MODE; '
            . 'IF EXISTS (SELECT 1 FROM core_npc_task) THEN '
            . "RAISE EXCEPTION 'NPC tasks are stored; they are authored data and are not dropped by a rollback'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('DROP TABLE IF EXISTS core_npc_task_save_mark');
        $this->addSql('DROP TABLE IF EXISTS core_npc_task_progress');
        $this->addSql('DROP SEQUENCE IF EXISTS core_npc_task_progress_seq');
        $this->addSql('DROP TABLE IF EXISTS core_npc_task');
    }
}
