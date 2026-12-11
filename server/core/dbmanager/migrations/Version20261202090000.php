<?php

/**
 * Keeps what a large rollback removes as a timeline branch the player can keep or delete.
 *
 * core_timeline_branch is one rollback: the playthrough, the loaded (or saved)
 * game time it went back to, the newest game time it removed, and the
 * player's answer (pending, kept or discarded). core_timeline_branch_row holds
 * each removed row as JSON, with the table it came from.
 *
 * Rows are captured by one AFTER DELETE statement trigger on each timeline
 * table, which copies the statement's deleted rows in a single insert. It
 * copies only while the transaction has set chevo.timeline_branch to a branch
 * id, which only PlaythroughDAO does around a rollback cut, so every other
 * delete (retention, editors, restores) is unaffected. Rows removed by cascade
 * from a cut parent are captured the same way. Memory embeddings and the
 * generated search column are left out; they can be rebuilt. Background Life
 * encounter participants, holds and loot are not archived: they are rebuilt
 * from the encounter's transitions and receipts, which are.
 *
 * Only tables of the current schema are touched, so a migration run in another
 * schema (the tests' temporary one) never reaches the application's tables. A
 * table missing from the schema is skipped. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261202090000 extends AbstractMigration
{
    // Timeline tables whose cut rows are archived. Background Life position samples are not: they are many and replaceable.
    public const ARCHIVED_TABLES = [
        'core_context_event',
        'core_player_diary',
        'core_player_diary_receipt',
        'core_requested_diary',
        'core_wait_diary',
        'core_wait_diary_job',
        'core_npc_private_thought',
        'core_physical_observation',
        'core_memory',
        'core_npc_runtime_history',
        'core_save_point',
        'core_npc_dynamic_profile_history',
        'core_bgl_history',
        'core_bgl_run',
        'core_bgl_diary',
        'core_bgl_letter',
        'core_bgl_letter_courier_receipt',
        'core_bgl_task',
        'core_bgl_ledger',
        'core_bgl_conversation',
        'core_bgl_encounter',
        'core_bgl_encounter_receipt',
        'core_bgl_encounter_transition',
        'core_game_milestone',
        'core_oghma_update',
        'core_npc_task_progress',
        'core_npc_task_save_mark',
        'core_come_closer_issued',
        'core_npc_greeting',
    ];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Archive rows removed by a large save rollback as a timeline branch';
    }

    /**
     * Creates the branch tables, the archive function and one trigger per timeline table.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_timeline_branch ('
            . 'branch_id UUID PRIMARY KEY, '
            . 'playthrough_id UUID NOT NULL REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'from_gamets BIGINT NOT NULL, '
            . 'to_gamets BIGINT NOT NULL, '
            . "cause TEXT NOT NULL CHECK (cause IN ('load', 'save')), "
            . 'session_id UUID DEFAULT NULL, '
            . "status TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'kept', 'discarded')), "
            . "summary JSONB NOT NULL DEFAULT '{}'::jsonb, "
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'decided_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'CHECK (to_gamets > from_gamets))'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_timeline_branch_playthrough ON core_timeline_branch (playthrough_id, created_at DESC)'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_timeline_branch_row ('
            . 'row_id BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY, '
            . 'branch_id UUID NOT NULL REFERENCES core_timeline_branch (branch_id) ON DELETE CASCADE, '
            . 'table_name TEXT NOT NULL, '
            . 'row_data JSONB NOT NULL)'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_timeline_branch_row_branch ON core_timeline_branch_row (branch_id, table_name)'
        );
        $this->addSql(<<<'SQL'
            CREATE OR REPLACE FUNCTION core_timeline_archive_row() RETURNS trigger LANGUAGE plpgsql
            SET search_path FROM CURRENT AS $body$
            DECLARE
                branch TEXT := current_setting('chevo.timeline_branch', true);
            BEGIN
                IF branch IS NOT NULL AND branch <> '' THEN
                    INSERT INTO core_timeline_branch_row (branch_id, table_name, row_data)
                    SELECT branch::uuid, TG_TABLE_NAME, to_jsonb(gone) - 'embedding_384' - 'embedding_768' - 'search_fts'
                    FROM archived_rows gone;
                END IF;
                RETURN NULL;
            END
            $body$
            SQL);
        $tables = "ARRAY['" . implode("', '", self::ARCHIVED_TABLES) . "']";
        $this->addSql(<<<SQL
            DO \$do\$
            DECLARE
                name TEXT;
            BEGIN
                -- A table no longer listed keeps no trigger.
                FOR name IN SELECT c.relname FROM pg_trigger t JOIN pg_class c ON c.oid = t.tgrelid
                    WHERE t.tgname = 'core_timeline_archive' AND c.relnamespace = current_schema()::regnamespace LOOP
                    EXECUTE format('DROP TRIGGER core_timeline_archive ON %I.%I', current_schema(), name);
                END LOOP;
                FOREACH name IN ARRAY {$tables} LOOP
                    IF to_regclass(format('%I.%I', current_schema(), name)) IS NOT NULL THEN
                        EXECUTE format(
                            'CREATE TRIGGER core_timeline_archive AFTER DELETE ON %I.%I REFERENCING OLD TABLE AS archived_rows '
                            || 'FOR EACH STATEMENT EXECUTE FUNCTION %I.core_timeline_archive_row()',
                            current_schema(), name, current_schema()
                        );
                    END IF;
                END LOOP;
            END
            \$do\$
            SQL);
    }

    /**
     * Removes the triggers, the function and the branch tables with every archived row.
     */
    public function down(Schema $schema): void
    {
        $tables = "ARRAY['" . implode("', '", self::ARCHIVED_TABLES) . "']";
        $this->addSql(<<<SQL
            DO \$do\$
            DECLARE
                name TEXT;
            BEGIN
                FOREACH name IN ARRAY {$tables} LOOP
                    IF to_regclass(format('%I.%I', current_schema(), name)) IS NOT NULL THEN
                        EXECUTE format('DROP TRIGGER IF EXISTS core_timeline_archive ON %I.%I', current_schema(), name);
                    END IF;
                END LOOP;
            END
            \$do\$
            SQL);
        $this->addSql('DROP FUNCTION IF EXISTS core_timeline_archive_row()');
        $this->addSql('DROP TABLE IF EXISTS core_timeline_branch_row');
        $this->addSql('DROP TABLE IF EXISTS core_timeline_branch');
    }
}
