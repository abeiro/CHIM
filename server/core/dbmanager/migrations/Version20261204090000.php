<?php

/**
 * Lets an editor delete keep its removed rows as an undoable timeline branch, and records every edit in an audit.
 *
 * core_timeline_branch gains the cause 'edit': one delete from the Event Log
 * (web) or from the in-game Chat page (game). The archive trigger of
 * Version20261202090000 already copies every row a delete removes, cascades
 * included, while chevo.timeline_branch is set; the editor sets it the same
 * way a rollback cut does. An edit branch may hold a single event, so its
 * game times may be equal. Its status is 'kept' while the rows stay deleted
 * and 'restored' once Undo has put them back. Edit branches are not rollbacks:
 * the Timelines page and the rollback branch limit leave them out.
 *
 * core_edit_audit is one row per editor change: when, which playthrough,
 * through which channel (web, game or mcp), from which address, what was done
 * to which ids, and the before and after values where they exist.
 *
 * Only tables of the current schema are touched. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261204090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Keep editor deletes as undoable timeline branches and add core_edit_audit';
    }

    /**
     * Replaces the branch checks with named ones that allow edit branches, and creates the audit table.
     */
    public function up(Schema $schema): void
    {
        // The original checks were unnamed; drop whichever check of the table mentions each column, then add named ones.
        $this->addSql(<<<'SQL'
            DO $do$
            DECLARE
                con RECORD;
            BEGIN
                IF to_regclass(format('%I.core_timeline_branch', current_schema())) IS NULL THEN
                    RETURN;
                END IF;
                FOR con IN SELECT c.conname FROM pg_constraint c
                    WHERE c.conrelid = format('%I.core_timeline_branch', current_schema())::regclass AND c.contype = 'c'
                      AND c.conname NOT IN ('core_timeline_branch_cause', 'core_timeline_branch_status', 'core_timeline_branch_span') LOOP
                    EXECUTE format('ALTER TABLE %I.core_timeline_branch DROP CONSTRAINT %I', current_schema(), con.conname);
                END LOOP;
                IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = 'core_timeline_branch_cause'
                    AND conrelid = format('%I.core_timeline_branch', current_schema())::regclass) THEN
                    EXECUTE format('ALTER TABLE %I.core_timeline_branch ADD CONSTRAINT core_timeline_branch_cause '
                        || 'CHECK (cause IN (''load'', ''save'', ''edit''))', current_schema());
                END IF;
                IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = 'core_timeline_branch_status'
                    AND conrelid = format('%I.core_timeline_branch', current_schema())::regclass) THEN
                    EXECUTE format('ALTER TABLE %I.core_timeline_branch ADD CONSTRAINT core_timeline_branch_status '
                        || 'CHECK (status IN (''pending'', ''kept'', ''discarded'', ''restored''))', current_schema());
                END IF;
                IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = 'core_timeline_branch_span'
                    AND conrelid = format('%I.core_timeline_branch', current_schema())::regclass) THEN
                    EXECUTE format('ALTER TABLE %I.core_timeline_branch ADD CONSTRAINT core_timeline_branch_span '
                        || 'CHECK (to_gamets > from_gamets OR (cause = ''edit'' AND to_gamets >= from_gamets))', current_schema());
                END IF;
            END
            $do$
            SQL);
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_timeline_branch_edit ON core_timeline_branch (playthrough_id, created_at DESC) '
            . "WHERE cause = 'edit'"
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_edit_audit ('
            . 'id BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY, '
            . 'playthrough_id UUID NOT NULL REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . "channel TEXT NOT NULL CHECK (channel IN ('web', 'game', 'mcp')), "
            . 'remote_addr TEXT DEFAULT NULL, '
            . 'action TEXT NOT NULL, '
            . "entity TEXT NOT NULL CHECK (entity IN ('event', 'memory', 'digest')), "
            . "entity_ids JSONB NOT NULL DEFAULT '[]'::jsonb, "
            . 'before JSONB DEFAULT NULL, '
            . 'after JSONB DEFAULT NULL, '
            . 'branch_id UUID DEFAULT NULL REFERENCES core_timeline_branch (branch_id) ON DELETE SET NULL)'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_edit_audit_playthrough ON core_edit_audit (playthrough_id, created_at DESC, id DESC)'
        );
    }

    /**
     * Drops the audit and edit branches, and puts back the original checks.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_edit_audit');
        $this->addSql('DROP INDEX IF EXISTS core_timeline_branch_edit');
        $this->addSql("DELETE FROM core_timeline_branch WHERE cause = 'edit'");
        $this->addSql("UPDATE core_timeline_branch SET status = 'kept' WHERE status = 'restored'");
        $this->addSql('ALTER TABLE core_timeline_branch DROP CONSTRAINT IF EXISTS core_timeline_branch_cause');
        $this->addSql('ALTER TABLE core_timeline_branch DROP CONSTRAINT IF EXISTS core_timeline_branch_status');
        $this->addSql('ALTER TABLE core_timeline_branch DROP CONSTRAINT IF EXISTS core_timeline_branch_span');
        $this->addSql("ALTER TABLE core_timeline_branch ADD CHECK (cause IN ('load', 'save'))");
        $this->addSql("ALTER TABLE core_timeline_branch ADD CHECK (status IN ('pending', 'kept', 'discarded'))");
        $this->addSql('ALTER TABLE core_timeline_branch ADD CHECK (to_gamets > from_gamets)');
    }
}
