<?php

/**
 * Adds the dormant conversation state tables: conversations, member tenures, operation receipts, chains, replies and deliveries.
 *
 * Only new tables; no existing table changes. Conversation provenance among
 * these tables is kept with RESTRICT. Links to playthroughs, personas,
 * assignments, characters, dialogue requests, queue messages and context
 * events are nullable with ON DELETE SET NULL next to an immutable original
 * value, so deleting those rows, purging finished queue rows and pruning
 * future context events stay possible. No cascade deletes. The partial
 * unique member index and every CHECK exist only here, not in the mappings.
 * Every CHECK branch tests nullable columns with IS NOT NULL explicitly, so a
 * NULL comparison can never make a branch pass.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261106090000 extends AbstractMigration
{
    // Newest first, the order down() drops them in.
    private const TABLES = [
        'core_conversation_delivery',
        'core_conversation_reply',
        'core_conversation_chain',
        'core_conversation_operation',
        'core_conversation_member',
        'core_conversation',
    ];

    private const UUID_V4 = '^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$';
    private const HASH = '^[0-9a-f]{64}$';
    private const RELPATH = '^[A-Za-z0-9_][A-Za-z0-9._-]*(/[A-Za-z0-9_][A-Za-z0-9._-]*)*$';
    private const TIMESTAMP = 'TIMESTAMP(6) WITH TIME ZONE';

    /**
     * Returns the description shown by the migration tool.
     */
    public function getDescription(): string
    {
        return 'Dormant conversation, member, operation, chain, reply and delivery tables';
    }

    /**
     * Creates the six tables; refuses when any of them already exists, so it never runs over tables made from the mappings.
     */
    public function up(Schema $schema): void
    {
        foreach (self::TABLES as $table) {
            $this->abortIf(
                $this->connection->fetchOne('SELECT to_regclass(:name)', ['name' => "public.{$table}"]) !== null,
                "public.{$table} already exists; it was left unchanged."
            );
        }
        $ts = self::TIMESTAMP;

        $this->addSql(
            'CREATE TABLE public.core_conversation ('
            . 'conversation_id UUID NOT NULL, original_playthrough_id UUID NOT NULL, playthrough_id UUID DEFAULT NULL, '
            . 'revision BIGINT DEFAULT 1 NOT NULL, state TEXT NOT NULL, created_gamets BIGINT NOT NULL, '
            . "timeline_eligible BOOLEAN DEFAULT true NOT NULL, created_at {$ts} NOT NULL, updated_at {$ts} NOT NULL, "
            . 'PRIMARY KEY (conversation_id), '
            . 'CONSTRAINT core_conversation_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES public.core_playthrough (playthrough_id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_conversation_live_check CHECK (playthrough_id IS NULL OR playthrough_id = original_playthrough_id), '
            . 'CONSTRAINT core_conversation_revision_check CHECK (revision >= 1), '
            . "CONSTRAINT core_conversation_state_check CHECK (state IN ('active', 'suspended', 'ended')), "
            . 'CONSTRAINT core_conversation_gamets_check CHECK (created_gamets >= 0)'
            . ')'
        );
        $this->addSql('CREATE INDEX core_conversation_original_state_idx ON public.core_conversation (original_playthrough_id, state)');
        $this->addSql('CREATE INDEX core_conversation_playthrough_idx ON public.core_conversation (playthrough_id)');

        $this->addSql(
            'CREATE TABLE public.core_conversation_member ('
            . 'conversation_id UUID NOT NULL, endpoint_key TEXT NOT NULL, joined_revision BIGINT NOT NULL, kind TEXT NOT NULL, '
            . 'original_persona_id UUID DEFAULT NULL, original_assignment_id UUID DEFAULT NULL, '
            . 'original_player_playthrough_id UUID DEFAULT NULL, original_character_id INT DEFAULT NULL, '
            . 'persona_id UUID DEFAULT NULL, assignment_id UUID DEFAULT NULL, player_playthrough_id UUID DEFAULT NULL, '
            . 'character_id INT DEFAULT NULL, removed_revision BIGINT DEFAULT NULL, created_gamets BIGINT NOT NULL, '
            . "timeline_eligible BOOLEAN DEFAULT true NOT NULL, role TEXT NOT NULL, created_at {$ts} NOT NULL, "
            . 'PRIMARY KEY (conversation_id, endpoint_key, joined_revision), '
            . 'CONSTRAINT core_conversation_member_conversation_fk FOREIGN KEY (conversation_id) '
            . 'REFERENCES public.core_conversation (conversation_id) ON DELETE RESTRICT, '
            . 'CONSTRAINT core_conversation_member_persona_fk FOREIGN KEY (persona_id) '
            . 'REFERENCES public.core_persona (persona_id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_conversation_member_assignment_fk FOREIGN KEY (assignment_id) '
            . 'REFERENCES public.core_actor_assignment (assignment_id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_conversation_member_player_fk FOREIGN KEY (player_playthrough_id) '
            . 'REFERENCES public.core_playthrough (playthrough_id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_conversation_member_character_fk FOREIGN KEY (character_id) '
            . 'REFERENCES public.core_npc (character_id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_conversation_member_identity_check CHECK ('
            . "(kind = 'player' AND original_player_playthrough_id IS NOT NULL AND original_persona_id IS NULL "
            . "AND original_assignment_id IS NULL AND endpoint_key = 'player:' || original_player_playthrough_id::text) "
            . "OR (kind = 'actor' AND original_assignment_id IS NOT NULL AND original_persona_id IS NULL "
            . 'AND original_player_playthrough_id IS NULL AND original_character_id IS NOT NULL '
            . "AND endpoint_key = 'actor:' || original_assignment_id::text) "
            . "OR (kind = 'persona' AND original_persona_id IS NOT NULL AND original_assignment_id IS NULL "
            . 'AND original_player_playthrough_id IS NULL AND original_character_id IS NOT NULL '
            . "AND endpoint_key = 'persona:' || original_persona_id::text)), "
            . 'CONSTRAINT core_conversation_member_live_check CHECK ('
            . '(persona_id IS NULL OR (original_persona_id IS NOT NULL AND persona_id = original_persona_id)) '
            . 'AND (assignment_id IS NULL OR (original_assignment_id IS NOT NULL AND assignment_id = original_assignment_id)) '
            . 'AND (player_playthrough_id IS NULL OR (original_player_playthrough_id IS NOT NULL '
            . 'AND player_playthrough_id = original_player_playthrough_id)) '
            . 'AND (character_id IS NULL OR (original_character_id IS NOT NULL AND character_id = original_character_id))), '
            . 'CONSTRAINT core_conversation_member_revision_check CHECK (joined_revision >= 1 '
            . 'AND (removed_revision IS NULL OR removed_revision >= joined_revision)), '
            . "CONSTRAINT core_conversation_member_role_check CHECK (role = 'participant'), "
            . 'CONSTRAINT core_conversation_member_gamets_check CHECK (created_gamets >= 0)'
            . ')'
        );
        $this->addSql(
            'CREATE UNIQUE INDEX core_conversation_member_current_idx ON public.core_conversation_member (conversation_id, endpoint_key) '
            . 'WHERE removed_revision IS NULL AND timeline_eligible'
        );
        $this->addSql('CREATE INDEX core_conversation_member_persona_idx ON public.core_conversation_member (persona_id)');
        $this->addSql('CREATE INDEX core_conversation_member_assignment_idx ON public.core_conversation_member (assignment_id)');
        $this->addSql('CREATE INDEX core_conversation_member_player_idx ON public.core_conversation_member (player_playthrough_id)');
        $this->addSql('CREATE INDEX core_conversation_member_character_idx ON public.core_conversation_member (character_id)');

        $this->addSql(
            'CREATE TABLE public.core_conversation_operation ('
            . 'operation_id UUID NOT NULL, original_playthrough_id UUID NOT NULL, load_generation BIGINT NOT NULL, '
            . 'client_load_id UUID NOT NULL, request_hash TEXT NOT NULL, outcome TEXT NOT NULL, response JSONB NOT NULL, '
            . "conversation_id UUID DEFAULT NULL, created_at {$ts} NOT NULL, "
            . 'PRIMARY KEY (operation_id), '
            . 'CONSTRAINT core_conversation_operation_conversation_fk FOREIGN KEY (conversation_id) '
            . 'REFERENCES public.core_conversation (conversation_id) ON DELETE RESTRICT, '
            . 'CONSTRAINT core_conversation_operation_generation_check CHECK (load_generation >= 0), '
            . "CONSTRAINT core_conversation_operation_hash_check CHECK (request_hash ~ '" . self::HASH . "'), "
            . "CONSTRAINT core_conversation_operation_outcome_check CHECK (outcome IN ('accepted', 'refused')), "
            . "CONSTRAINT core_conversation_operation_response_check CHECK (jsonb_typeof(response) = 'object')"
            . ')'
        );
        $this->addSql('CREATE INDEX core_conversation_operation_original_created_idx ON public.core_conversation_operation (original_playthrough_id, created_at)');
        $this->addSql('CREATE INDEX core_conversation_operation_conversation_idx ON public.core_conversation_operation (conversation_id)');

        $this->addSql(
            'CREATE TABLE public.core_conversation_chain ('
            . 'chain_id UUID NOT NULL, conversation_id UUID NOT NULL, original_playthrough_id UUID NOT NULL, '
            . 'load_generation BIGINT NOT NULL, client_load_id UUID NOT NULL, revision BIGINT DEFAULT 1 NOT NULL, '
            . "state TEXT NOT NULL, source TEXT NOT NULL, created_gamets BIGINT NOT NULL, created_at {$ts} NOT NULL, "
            . "expires_at {$ts} NOT NULL, turns_reserved INT DEFAULT 0 NOT NULL, decision_calls_reserved INT DEFAULT 0 NOT NULL, "
            . 'max_turns INT NOT NULL, max_calls INT NOT NULL, '
            . 'PRIMARY KEY (chain_id), '
            . 'CONSTRAINT core_conversation_chain_conversation_fk FOREIGN KEY (conversation_id) '
            . 'REFERENCES public.core_conversation (conversation_id) ON DELETE RESTRICT, '
            . 'CONSTRAINT core_conversation_chain_generation_check CHECK (load_generation >= 0), '
            . 'CONSTRAINT core_conversation_chain_revision_check CHECK (revision >= 1), '
            . "CONSTRAINT core_conversation_chain_state_check CHECK (state IN ('open', 'cancelled', 'ended')), "
            . "CONSTRAINT core_conversation_chain_source_check CHECK (source IN ('player', 'commentary', 'action_followup')), "
            . 'CONSTRAINT core_conversation_chain_gamets_check CHECK (created_gamets >= 0), '
            . "CONSTRAINT core_conversation_chain_expiry_check CHECK (expires_at > created_at AND expires_at <= created_at + INTERVAL '120 seconds'), "
            . 'CONSTRAINT core_conversation_chain_budget_check CHECK (max_turns BETWEEN 1 AND 4 AND max_calls BETWEEN 0 AND 3 '
            . 'AND turns_reserved BETWEEN 0 AND max_turns AND decision_calls_reserved BETWEEN 0 AND max_calls), '
            . "CONSTRAINT core_conversation_chain_commentary_check CHECK (source <> 'commentary' OR (max_turns = 1 AND max_calls = 0))"
            . ')'
        );
        $this->addSql('CREATE INDEX core_conversation_chain_original_state_idx ON public.core_conversation_chain (original_playthrough_id, state)');
        $this->addSql('CREATE INDEX core_conversation_chain_conversation_idx ON public.core_conversation_chain (conversation_id)');
        $this->addSql(
            'CREATE INDEX core_conversation_chain_fence_state_idx ON public.core_conversation_chain '
            . '(original_playthrough_id, load_generation, client_load_id, state)'
        );

        $this->addSql(
            'CREATE TABLE public.core_conversation_reply ('
            . 'reply_id UUID NOT NULL, chain_id UUID NOT NULL, turn_index INT NOT NULL, original_request_id TEXT NOT NULL, '
            . 'request_id TEXT DEFAULT NULL, operation_id UUID DEFAULT NULL, input_mode TEXT NOT NULL, source_reply_id UUID DEFAULT NULL, '
            . 'original_source_event_id BIGINT DEFAULT NULL, source_event_id BIGINT DEFAULT NULL, source_created_gamets BIGINT DEFAULT NULL, '
            . 'created_gamets BIGINT NOT NULL, admission_identity JSONB NOT NULL, capture JSONB DEFAULT NULL, capture_hash TEXT DEFAULT NULL, '
            . "generation_state TEXT NOT NULL, expected_segments INT DEFAULT NULL, continuation_state TEXT DEFAULT 'none' NOT NULL, "
            . "expires_at {$ts} NOT NULL, created_at {$ts} NOT NULL, "
            . 'PRIMARY KEY (reply_id), '
            . 'CONSTRAINT core_conversation_reply_chain_fk FOREIGN KEY (chain_id) '
            . 'REFERENCES public.core_conversation_chain (chain_id) ON DELETE RESTRICT, '
            . 'CONSTRAINT core_conversation_reply_request_fk FOREIGN KEY (request_id) '
            . 'REFERENCES public.core_dialogue_request (request_id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_conversation_reply_operation_fk FOREIGN KEY (operation_id) '
            . 'REFERENCES public.core_conversation_operation (operation_id) ON DELETE RESTRICT, '
            . 'CONSTRAINT core_conversation_reply_source_reply_fk FOREIGN KEY (source_reply_id) '
            . 'REFERENCES public.core_conversation_reply (reply_id) ON DELETE RESTRICT, '
            . 'CONSTRAINT core_conversation_reply_source_event_fk FOREIGN KEY (source_event_id) '
            . 'REFERENCES public.core_context_event (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_conversation_reply_turn_check CHECK (turn_index BETWEEN 1 AND 4), '
            . "CONSTRAINT core_conversation_reply_request_check CHECK (original_request_id ~ '" . self::UUID_V4 . "' "
            . 'AND (request_id IS NULL OR request_id = original_request_id)), '
            . 'CONSTRAINT core_conversation_reply_event_live_check CHECK (source_event_id IS NULL OR source_event_id = original_source_event_id), '
            . "CONSTRAINT core_conversation_reply_mode_check CHECK ("
            . "(input_mode = 'player' AND operation_id IS NOT NULL AND source_reply_id IS NULL AND original_source_event_id IS NULL "
            . 'AND source_event_id IS NULL AND source_created_gamets IS NULL) '
            . "OR (input_mode = 'rechat' AND operation_id IS NULL AND source_reply_id IS NOT NULL AND source_created_gamets IS NOT NULL "
            . 'AND original_source_event_id IS NULL AND source_event_id IS NULL) '
            . "OR (input_mode IN ('commentary', 'action_followup') AND operation_id IS NULL AND source_reply_id IS NULL "
            . 'AND original_source_event_id IS NOT NULL AND source_created_gamets IS NOT NULL)), '
            . 'CONSTRAINT core_conversation_reply_gamets_check CHECK (created_gamets >= 0 AND (source_created_gamets IS NULL OR source_created_gamets >= 0)), '
            . "CONSTRAINT core_conversation_reply_identity_check CHECK (jsonb_typeof(admission_identity) = 'object'), "
            . "CONSTRAINT core_conversation_reply_capture_check CHECK ((capture IS NULL AND capture_hash IS NULL) "
            . "OR (capture IS NOT NULL AND capture_hash IS NOT NULL AND jsonb_typeof(capture) = 'object' AND capture_hash ~ '" . self::HASH . "')), "
            . "CONSTRAINT core_conversation_reply_generation_check CHECK (generation_state IN ('pending', 'sealed', 'failed', 'cancelled') "
            . "AND (generation_state <> 'sealed' OR (capture IS NOT NULL AND expected_segments IS NOT NULL))), "
            . 'CONSTRAINT core_conversation_reply_segments_check CHECK (expected_segments IS NULL OR expected_segments BETWEEN 1 AND 16), '
            . "CONSTRAINT core_conversation_reply_continuation_check CHECK (continuation_state IN ('none', 'claiming', 'consumed', 'ended') "
            . "AND (continuation_state NOT IN ('claiming', 'consumed') OR generation_state = 'sealed')), "
            . "CONSTRAINT core_conversation_reply_expiry_check CHECK (expires_at > created_at AND expires_at <= created_at + INTERVAL '45 seconds')"
            . ')'
        );
        $this->addSql('CREATE UNIQUE INDEX core_conversation_reply_original_request_idx ON public.core_conversation_reply (original_request_id)');
        $this->addSql('CREATE UNIQUE INDEX core_conversation_reply_request_idx ON public.core_conversation_reply (request_id)');
        $this->addSql('CREATE UNIQUE INDEX core_conversation_reply_operation_idx ON public.core_conversation_reply (operation_id)');
        $this->addSql('CREATE UNIQUE INDEX core_conversation_reply_chain_turn_idx ON public.core_conversation_reply (chain_id, turn_index)');
        $this->addSql('CREATE INDEX core_conversation_reply_source_reply_idx ON public.core_conversation_reply (source_reply_id)');
        $this->addSql('CREATE INDEX core_conversation_reply_source_event_idx ON public.core_conversation_reply (source_event_id)');

        $this->addSql(
            'CREATE TABLE public.core_conversation_delivery ('
            . 'delivery_id UUID NOT NULL, original_message_id BIGINT NOT NULL, message_id BIGINT DEFAULT NULL, reply_id UUID NOT NULL, '
            . "segment_index INT NOT NULL, state TEXT DEFAULT 'pending' NOT NULL, capture_hash TEXT NOT NULL, "
            . 'audio_relpath TEXT DEFAULT NULL, audio_bytes BIGINT DEFAULT NULL, lease_revision BIGINT DEFAULT 0 NOT NULL, '
            . "lease_sequence BIGINT DEFAULT 0 NOT NULL, lease_request_hash TEXT DEFAULT NULL, lease_expires_at {$ts} DEFAULT NULL, "
            . 'terminal_receipt_hash TEXT DEFAULT NULL, terminal_disposition JSONB DEFAULT NULL, '
            . 'original_event_id BIGINT DEFAULT NULL, event_id BIGINT DEFAULT NULL, '
            . "created_at {$ts} NOT NULL, updated_at {$ts} NOT NULL, "
            . 'PRIMARY KEY (delivery_id), '
            . 'CONSTRAINT core_conversation_delivery_message_fk FOREIGN KEY (message_id) '
            . 'REFERENCES public.core_message_queue (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_conversation_delivery_reply_fk FOREIGN KEY (reply_id) '
            . 'REFERENCES public.core_conversation_reply (reply_id) ON DELETE RESTRICT, '
            . 'CONSTRAINT core_conversation_delivery_event_fk FOREIGN KEY (event_id) '
            . 'REFERENCES public.core_context_event (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_conversation_delivery_live_check CHECK (original_message_id >= 1 '
            . 'AND (message_id IS NULL OR message_id = original_message_id) '
            . 'AND (event_id IS NULL OR (original_event_id IS NOT NULL AND event_id = original_event_id))), '
            . 'CONSTRAINT core_conversation_delivery_segment_check CHECK (segment_index BETWEEN 0 AND 15), '
            . "CONSTRAINT core_conversation_delivery_state_check CHECK (state IN ('pending', 'playing', 'spoken', 'interrupted', 'skipped', 'unknown')), "
            . "CONSTRAINT core_conversation_delivery_hash_check CHECK (capture_hash ~ '" . self::HASH . "' "
            . "AND (lease_request_hash IS NULL OR lease_request_hash ~ '" . self::HASH . "') "
            . "AND (terminal_receipt_hash IS NULL OR terminal_receipt_hash ~ '" . self::HASH . "')), "
            . 'CONSTRAINT core_conversation_delivery_audio_check CHECK ((audio_relpath IS NULL AND audio_bytes IS NULL) '
            . 'OR (audio_relpath IS NOT NULL AND audio_bytes IS NOT NULL AND audio_bytes BETWEEN 1 AND 16777216 AND length(audio_relpath) <= 512 '
            . "AND audio_relpath ~ '" . self::RELPATH . "')), "
            . "CONSTRAINT core_conversation_delivery_audible_check CHECK (state NOT IN ('playing', 'spoken') OR audio_relpath IS NOT NULL), "
            . 'CONSTRAINT core_conversation_delivery_lease_check CHECK ('
            . '(lease_request_hash IS NULL AND lease_expires_at IS NULL AND lease_revision = 0 AND lease_sequence = 0) '
            . 'OR (lease_request_hash IS NOT NULL AND lease_expires_at IS NOT NULL AND lease_revision >= 1 AND lease_sequence >= 0)), '
            . "CONSTRAINT core_conversation_delivery_started_check CHECK (state NOT IN ('playing', 'spoken') OR lease_revision >= 1), "
            . 'CONSTRAINT core_conversation_delivery_terminal_check CHECK ('
            . "(state IN ('pending', 'playing') AND terminal_receipt_hash IS NULL AND terminal_disposition IS NULL) "
            . "OR (state IN ('spoken', 'interrupted', 'skipped', 'unknown') AND terminal_receipt_hash IS NOT NULL AND terminal_disposition IS NOT NULL "
            . "AND jsonb_typeof(terminal_disposition) = 'object'))"
            . ')'
        );
        $this->addSql('CREATE UNIQUE INDEX core_conversation_delivery_original_message_idx ON public.core_conversation_delivery (original_message_id)');
        $this->addSql('CREATE UNIQUE INDEX core_conversation_delivery_message_idx ON public.core_conversation_delivery (message_id)');
        $this->addSql('CREATE UNIQUE INDEX core_conversation_delivery_reply_segment_idx ON public.core_conversation_delivery (reply_id, segment_index)');
        $this->addSql('CREATE INDEX core_conversation_delivery_reply_state_idx ON public.core_conversation_delivery (reply_id, state)');
        $this->addSql('CREATE INDEX core_conversation_delivery_event_idx ON public.core_conversation_delivery (event_id)');
    }

    /**
     * Drops the six tables only while they are all empty; refuses otherwise, because they hold conversation history and receipts.
     *
     * The migrator runs down() and then the queued DROPs inside one migration
     * transaction. The ACCESS EXCLUSIVE locks taken here, the mode DROP TABLE
     * takes anyway, are held by that transaction until it commits after the
     * DROPs, so no writer can commit rows between the emptiness check and the
     * drop. Locks go parent first, the order the DAO's conversation locks
     * already use. Without an active transaction the locks would end before
     * the DROPs run, so down() refuses.
     */
    public function down(Schema $schema): void
    {
        $this->abortIf(
            !$this->connection->isTransactionActive(),
            'Version20261106090000 can only be reverted inside the migration transaction; it was left unchanged.'
        );
        $this->connection->executeStatement(
            'LOCK TABLE ' . implode(', ', array_map(static fn (string $table): string => "public.{$table}", array_reverse(self::TABLES)))
            . ' IN ACCESS EXCLUSIVE MODE'
        );
        foreach (self::TABLES as $table) {
            $this->abortIf(
                (int) $this->connection->fetchOne("SELECT count(*) FROM (SELECT 1 FROM public.{$table} LIMIT 1) r") > 0,
                "Version20261106090000 cannot be reverted: public.{$table} holds conversation history; it was left unchanged."
            );
        }
        foreach (self::TABLES as $table) {
            $this->addSql("DROP TABLE public.{$table}");
        }
    }
}
