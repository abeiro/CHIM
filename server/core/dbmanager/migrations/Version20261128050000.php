<?php

/**
 * Adds core_interact_run and core_interact_receipt for code-owned Interact compositions.
 *
 * It runs after the plugin_action receipt check (Version20261128044000). It does
 * not alter core_action_receipt, plugin_action, go_to_sleep, or any earlier
 * migration. A run belongs to one playthrough and one client request, and its
 * only target column is target_rid. A receipt belongs to that run. Rollback
 * refuses while any receipt row remains, then drops only these two tables.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128050000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create interact composition runs and their durable receipts';
    }

    /**
     * Creates the run and receipt tables. A second run finds them already there.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_interact_run ('
            . 'run_id UUID NOT NULL, '
            . 'request_id UUID NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'composition_id TEXT NOT NULL, '
            . 'composition_rev INTEGER NOT NULL, '
            . 'target_rid CHAR(8) NOT NULL, '
            . 'plan JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'expires_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (run_id), '
            . 'CONSTRAINT core_interact_run_request UNIQUE (session_id, request_id), '
            . 'CONSTRAINT core_interact_run_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . "CONSTRAINT core_interact_run_composition CHECK (composition_id ~ '^[a-z][a-z0-9_]{0,16}:[a-z][a-z0-9_]{0,32}$'), "
            . 'CONSTRAINT core_interact_run_rev CHECK (composition_rev BETWEEN 1 AND 2147483647), '
            . "CONSTRAINT core_interact_run_target_rid CHECK (target_rid ~ '^[0-9A-F]{8}$' AND target_rid <> '00000000')"
            . ')'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_interact_receipt ('
            . 'run_id UUID NOT NULL, '
            . 'steps JSONB NOT NULL, '
            . 'narration TEXT NOT NULL, '
            . 'recorded_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (run_id), '
            . 'CONSTRAINT core_interact_receipt_run_fk FOREIGN KEY (run_id) '
            . 'REFERENCES core_interact_run (run_id) ON DELETE CASCADE'
            . ')'
        );
    }

    /**
     * Drops the new tables only. Stored receipts prevent rollback.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_interact_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . 'IF EXISTS (SELECT 1 FROM core_interact_receipt) THEN '
            . "RAISE EXCEPTION 'interact composition receipts prevent rollback'; "
            . 'END IF; END $$'
        );
        $this->addSql('DROP TABLE IF EXISTS core_interact_receipt');
        $this->addSql('DROP TABLE IF EXISTS core_interact_run');
    }
}
