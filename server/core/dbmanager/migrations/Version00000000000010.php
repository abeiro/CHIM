<?php

/**
 * Add the memory recall audit: one row for every memory search of a dialogue request.
 *
 * A dialogue request searches the answering NPC's memories before the LLM call (phase "prompt") and again after the
 * reply has reached the game (phase "after_reply"). Each row says what MiniMe answered for the line, how the search
 * was made, which memories it found and, when it found none or did not search, why. Rows belong to the playthrough
 * and go with it; a load of an earlier save keeps them, because they record what happened, not the game state.
 * bin/log-maintenance.php prunes them after the request log retention.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version00000000000010 extends AbstractMigration
{
    /** Describe the change in the database status list. */
    public function getDescription(): string
    {
        return 'Add the memory recall audit of dialogue requests';
    }

    /** Create the table with its checks, indexes and comment. */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE core_memory_recall_audit (
                id bigserial PRIMARY KEY,
                created_at timestamptz NOT NULL DEFAULT now(),
                request_id text NOT NULL,
                chain_id text,
                playthrough_id uuid NOT NULL REFERENCES core_playthrough(playthrough_id) ON DELETE CASCADE,
                character_id integer NOT NULL,
                gamets bigint NOT NULL,
                phase text NOT NULL,
                input_mode text,
                query_text text NOT NULL,
                minime jsonb NOT NULL,
                search jsonb NOT NULL,
                outcome text NOT NULL,
                reason text NOT NULL,
                memory_ids jsonb NOT NULL DEFAULT '[]'::jsonb,
                candidate_count integer NOT NULL DEFAULT 0,
                candidates jsonb NOT NULL DEFAULT '[]'::jsonb,
                search_ms integer,
                error_message text,
                CONSTRAINT core_memory_recall_audit_phase_check CHECK (phase IN ('prompt', 'after_reply')),
                CONSTRAINT core_memory_recall_audit_outcome_check CHECK (outcome IN ('found', 'none', 'skipped', 'disabled', 'failed')),
                CONSTRAINT core_memory_recall_audit_json_check CHECK (
                    jsonb_typeof(minime) = 'object' AND jsonb_typeof(search) = 'object'
                    AND jsonb_typeof(memory_ids) = 'array' AND jsonb_typeof(candidates) = 'array'
                ),
                CONSTRAINT core_memory_recall_audit_counts_check CHECK (candidate_count >= 0 AND (search_ms IS NULL OR search_ms >= 0))
            )
            SQL);
        $this->addSql('CREATE INDEX core_memory_recall_audit_request_idx ON core_memory_recall_audit (request_id)');
        $this->addSql('CREATE INDEX core_memory_recall_audit_created_idx ON core_memory_recall_audit (created_at)');
        $this->addSql('CREATE INDEX core_memory_recall_audit_npc_idx ON core_memory_recall_audit (playthrough_id, character_id, created_at)');
        $this->addSql("COMMENT ON TABLE core_memory_recall_audit IS 'One memory search of a dialogue request: the MiniMe answer, how it searched, what it found and why not.'");
    }

    /** Remove the table; the audit rows are lost and nothing else changes. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_memory_recall_audit');
    }
}
