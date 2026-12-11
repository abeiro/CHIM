<?php

/**
 * Adds the distro assistant tables: conversations, turns, messages, proposals and the audit log.
 *
 * The assistant (managers/AssistantManager) keeps its own history, apart from NPC context, memory and
 * narrator checkpoints. A web conversation has no playthrough; a game conversation belongs to one.
 * Proposals are the changes the assistant prepared; only an approval from the web card runs one.
 * The audit log is append-only and never holds prompts, replies or secrets. Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261206213700 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the distro assistant conversation, turn, message, proposal and audit tables';
    }

    /**
     * Creates the five tables and their indexes. Each statement skips what already exists.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_assistant_conversation ('
            . 'id UUID PRIMARY KEY, '
            . "surface TEXT NOT NULL CONSTRAINT core_assistant_conversation_surface CHECK (surface IN ('web', 'game')), "
            . 'playthrough_id UUID NULL, '
            . 'title TEXT NOT NULL DEFAULT \'\' CONSTRAINT core_assistant_conversation_title CHECK (char_length(title) <= 120), '
            . 'archived BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'created_at TIMESTAMPTZ NOT NULL DEFAULT now(), '
            . 'updated_at TIMESTAMPTZ NOT NULL DEFAULT now())'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_assistant_conversation_recent_idx '
            . 'ON core_assistant_conversation (surface, archived, updated_at DESC)'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_assistant_turn ('
            . 'id UUID PRIMARY KEY, '
            . 'conversation_id UUID NOT NULL REFERENCES core_assistant_conversation (id) ON DELETE CASCADE, '
            . 'operation_id UUID NULL, '
            . 'session_id UUID NULL, '
            . "source TEXT NOT NULL CONSTRAINT core_assistant_turn_source CHECK (source IN ('web', 'typed', 'ptt')), "
            . "state TEXT NOT NULL CONSTRAINT core_assistant_turn_state CHECK (state IN ('queued', 'running', 'completed', 'failed', 'cancelled')), "
            . 'error TEXT NULL, '
            . 'created_at TIMESTAMPTZ NOT NULL DEFAULT now(), '
            . 'finished_at TIMESTAMPTZ NULL)'
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_assistant_turn_operation_idx '
            . 'ON core_assistant_turn (operation_id) WHERE operation_id IS NOT NULL'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_assistant_turn_conversation_idx ON core_assistant_turn (conversation_id, created_at)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_assistant_turn_recent_idx ON core_assistant_turn (created_at)');
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_assistant_message ('
            . 'id BIGSERIAL PRIMARY KEY, '
            . 'conversation_id UUID NOT NULL REFERENCES core_assistant_conversation (id) ON DELETE CASCADE, '
            . 'turn_id UUID NULL REFERENCES core_assistant_turn (id) ON DELETE CASCADE, '
            . "role TEXT NOT NULL CONSTRAINT core_assistant_message_role CHECK (role IN ('user', 'assistant', 'tool', 'proposal', 'result')), "
            . 'text TEXT NOT NULL CONSTRAINT core_assistant_message_text CHECK (char_length(text) <= 16000), '
            . 'data JSONB NULL, '
            . 'created_at TIMESTAMPTZ NOT NULL DEFAULT now())'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_assistant_message_conversation_idx ON core_assistant_message (conversation_id, id)');
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_assistant_proposal ('
            . 'id UUID PRIMARY KEY, '
            . 'conversation_id UUID NOT NULL REFERENCES core_assistant_conversation (id) ON DELETE CASCADE, '
            . 'turn_id UUID NULL REFERENCES core_assistant_turn (id) ON DELETE SET NULL, '
            . 'kind TEXT NOT NULL CONSTRAINT core_assistant_proposal_kind CHECK (char_length(kind) BETWEEN 1 AND 40), '
            . 'card JSONB NOT NULL, '
            . 'plan JSONB NOT NULL, '
            . 'plan_hash TEXT NOT NULL CONSTRAINT core_assistant_proposal_hash CHECK (plan_hash ~ \'^[0-9a-f]{64}$\'), '
            . "state TEXT NOT NULL CONSTRAINT core_assistant_proposal_state CHECK (state IN ('pending', 'running', 'verified', 'unverified', 'failed', 'conflict', 'stale', 'busy', 'cancelled', 'expired', 'not_executed', 'undone')), "
            . 'result JSONB NULL, '
            . 'undo JSONB NULL, '
            . 'expires_at TIMESTAMPTZ NOT NULL, '
            . 'decided_at TIMESTAMPTZ NULL, '
            . 'created_at TIMESTAMPTZ NOT NULL DEFAULT now())'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_assistant_proposal_conversation_idx ON core_assistant_proposal (conversation_id, created_at)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_assistant_proposal_pending_idx ON core_assistant_proposal (state) WHERE state = \'pending\'');
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_assistant_audit ('
            . 'id BIGSERIAL PRIMARY KEY, '
            . 'at TIMESTAMPTZ NOT NULL DEFAULT now(), '
            . "surface TEXT NOT NULL CONSTRAINT core_assistant_audit_surface CHECK (surface IN ('web', 'game')), "
            . 'actor TEXT NOT NULL CONSTRAINT core_assistant_audit_actor CHECK (char_length(actor) BETWEEN 1 AND 80), '
            . 'event TEXT NOT NULL CONSTRAINT core_assistant_audit_event CHECK (char_length(event) BETWEEN 1 AND 40), '
            . 'proposal_id UUID NULL, '
            . 'kind TEXT NULL, '
            . 'target TEXT NULL CONSTRAINT core_assistant_audit_target CHECK (target IS NULL OR char_length(target) <= 120), '
            . 'plan_hash TEXT NULL, '
            . 'outcome TEXT NULL CONSTRAINT core_assistant_audit_outcome CHECK (outcome IS NULL OR char_length(outcome) <= 40), '
            . 'receipt TEXT NULL CONSTRAINT core_assistant_audit_receipt CHECK (receipt IS NULL OR char_length(receipt) <= 120))'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_assistant_audit_at_idx ON core_assistant_audit (at DESC)');
    }

    /**
     * Drops the assistant tables. No other table refers to them.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_assistant_audit');
        $this->addSql('DROP TABLE IF EXISTS core_assistant_proposal');
        $this->addSql('DROP TABLE IF EXISTS core_assistant_message');
        $this->addSql('DROP TABLE IF EXISTS core_assistant_turn');
        $this->addSql('DROP TABLE IF EXISTS core_assistant_conversation');
    }
}
