<?php

/**
 * Adds the Player diary tables: its switches and standing consent per playthrough, its private entries and its replay receipts (managers/Diary/PLAYER.md).
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261126101500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create the Player diary settings, entry and receipt tables';
    }

    /**
     * Creates the three tables; running it again changes nothing.
     *
     * core_player_diary_setting holds one row per playthrough that the player
     * changed: the switches, the standing consent and a revision that every
     * change moves on. A playthrough without a row has every switch off. It
     * goes with its playthrough, and saves and loads never touch it.
     * core_player_diary holds the entries, "running" while their one provider
     * call is out and "written" once stored; it goes with its playthrough,
     * with the event of its newest source and with the time skip that
     * triggered it, so loading an earlier save deletes entries about the
     * discarded future. core_player_diary_receipt records how each trigger
     * (a page operation or a time skip) ended, so the same trigger is never
     * handled twice; it goes with its time skip and with its entry. Nothing
     * here feeds a prompt or a memory.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_player_diary_setting ('
            . 'playthrough_id UUID NOT NULL, '
            . 'enabled BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'after_sleep BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'after_wait BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'standing_consent CHAR(64) DEFAULT NULL, '
            . 'consent_granted_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'revision BIGINT NOT NULL DEFAULT 0, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'PRIMARY KEY (playthrough_id), '
            . 'CONSTRAINT core_player_diary_setting_revision CHECK (revision >= 0), '
            . "CONSTRAINT core_player_diary_setting_consent CHECK ((standing_consent IS NULL AND consent_granted_at IS NULL) "
            . "OR (standing_consent ~ '^[0-9a-f]{64}$' AND consent_granted_at IS NOT NULL)), "
            . 'CONSTRAINT core_player_diary_setting_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_player_diary ('
            . 'id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'scope_key TEXT NOT NULL, '
            . 'trigger_kind TEXT NOT NULL, '
            . 'trigger_event_id BIGINT DEFAULT NULL, '
            . 'operation_id UUID NOT NULL, '
            . 'status TEXT NOT NULL, '
            . 'settings_revision BIGINT NOT NULL, '
            . 'connector_id INTEGER DEFAULT NULL, '
            . 'source_digest CHAR(64) NOT NULL, '
            . 'source_event_ids JSONB NOT NULL, '
            . 'source_count INTEGER NOT NULL, '
            . 'last_event_id BIGINT NOT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'gametm BIGINT NOT NULL, '
            . 'text TEXT DEFAULT NULL, '
            . 'started_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'written_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_player_diary_scope_key UNIQUE (playthrough_id, scope_key), '
            . 'CONSTRAINT core_player_diary_operation_key UNIQUE (operation_id), '
            . "CONSTRAINT core_player_diary_status CHECK (status IN ('running', 'written')), "
            . "CONSTRAINT core_player_diary_trigger CHECK ((trigger_kind = 'manual' AND trigger_event_id IS NULL AND source_count >= 1) "
            . "OR (trigger_kind IN ('sleep', 'wait') AND trigger_event_id IS NOT NULL)), "
            . "CONSTRAINT core_player_diary_text CHECK ((status = 'running' AND text IS NULL AND written_at IS NULL) "
            . "OR (status = 'written' AND text IS NOT NULL AND LENGTH(text) BETWEEN 1 AND 4000 AND written_at IS NOT NULL)), "
            . "CONSTRAINT core_player_diary_digest CHECK (source_digest ~ '^[0-9a-f]{64}$'), "
            . "CONSTRAINT core_player_diary_sources CHECK (jsonb_typeof(source_event_ids) = 'array' "
            . 'AND jsonb_array_length(source_event_ids) = source_count AND source_count BETWEEN 0 AND 30), '
            . 'CONSTRAINT core_player_diary_time CHECK (gamets >= 0 AND gametm >= 0), '
            . 'CONSTRAINT core_player_diary_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_player_diary_connector_fk FOREIGN KEY (connector_id) '
            . 'REFERENCES core_llm_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_player_diary_last_event_fk FOREIGN KEY (last_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_player_diary_trigger_event_fk FOREIGN KEY (trigger_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_player_diary_last_event_idx ON core_player_diary (last_event_id)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_player_diary_trigger_event_idx ON core_player_diary (trigger_event_id)');
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_player_diary_read_idx '
            . 'ON core_player_diary (playthrough_id, status, gamets DESC, gametm DESC, id DESC)'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_player_diary_receipt ('
            . 'id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'scope_key TEXT NOT NULL, '
            . 'trigger_kind TEXT NOT NULL, '
            . 'trigger_event_id BIGINT DEFAULT NULL, '
            . 'request_id TEXT DEFAULT NULL, '
            . 'outcome TEXT NOT NULL, '
            . 'reason TEXT DEFAULT NULL, '
            . 'entry_id BIGINT DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'finished_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_player_diary_receipt_scope_key UNIQUE (playthrough_id, scope_key), '
            . "CONSTRAINT core_player_diary_receipt_outcome CHECK (outcome IN ('running', 'written', 'existing', 'skipped', 'failed', 'revoked')), "
            . "CONSTRAINT core_player_diary_receipt_trigger CHECK ((trigger_kind = 'manual' AND trigger_event_id IS NULL AND request_id IS NULL) "
            . "OR (trigger_kind IN ('sleep', 'wait') AND trigger_event_id IS NOT NULL AND request_id IS NOT NULL)), "
            . "CONSTRAINT core_player_diary_receipt_reason CHECK (reason IS NULL OR reason ~ '^[a-z_]{1,40}$'), "
            . 'CONSTRAINT core_player_diary_receipt_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_player_diary_receipt_trigger_event_fk FOREIGN KEY (trigger_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_player_diary_receipt_entry_fk FOREIGN KEY (entry_id) '
            . 'REFERENCES core_player_diary (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_player_diary_receipt_trigger_event_idx ON core_player_diary_receipt (trigger_event_id)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_player_diary_receipt_entry_idx ON core_player_diary_receipt (entry_id)');
    }

    /**
     * Drops the three tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_player_diary_receipt');
        $this->addSql('DROP TABLE IF EXISTS core_player_diary');
        $this->addSql('DROP TABLE IF EXISTS core_player_diary_setting');
    }
}
