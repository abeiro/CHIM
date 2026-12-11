<?php

/**
 * Adds the B3 physical observation and captured context schema: captured event provenance, reference slots,
 * ingest receipts, immutable physical observations and the per-binding inventory cursors.
 *
 * core_context_event gains nullable captured columns; legacy rows keep them
 * null and recorded_hook_claimed true, so no legacy hook ever replays.
 * Physical rows and receipts are immutable evidence and are never
 * garbage-collected; only their live context_event_id pointers become null
 * when an event is pruned. Reference slots belong to their event and are
 * deleted with it (ON DELETE CASCADE). No table references core_npc or core_npc_actor,
 * so deleting a character never deletes evidence. Nothing is imported from
 * core_npc.extended_data.inventory.
 *
 * CHECKs, partial indexes and foreign keys exist only here; the mapped base
 * entities carry columns, primary keys, the full unique constraint and
 * ordinary indexes, as in B2. Every statement only adds what is missing, so
 * fresh, repeated and partial runs are harmless.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105180000 extends AbstractMigration
{
    /**
     * Adds the columns, tables, constraints and indexes that are missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_context_event '
            . 'ADD COLUMN IF NOT EXISTS operation_id UUID DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS load_generation BIGINT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS client_load_id UUID DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS capture_seq BIGINT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS origin_envelope JSONB DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS reference_state TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS recorded_hook_claimed BOOLEAN NOT NULL DEFAULT TRUE'
        );
        $this->addCheck('core_context_event', 'core_context_event_reference_state_check', "reference_state IS NULL OR reference_state IN ('pending', 'complete')");
        $this->addCheck(
            'core_context_event',
            'core_context_event_captured_check',
            '(operation_id IS NULL AND load_generation IS NULL AND client_load_id IS NULL AND capture_seq IS NULL '
            . 'AND origin_envelope IS NULL AND reference_state IS NULL) '
            . 'OR (operation_id IS NOT NULL AND load_generation IS NOT NULL AND client_load_id IS NOT NULL AND capture_seq IS NOT NULL '
            . 'AND origin_envelope IS NOT NULL AND reference_state IS NOT NULL)'
        );
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS ux_context_event_operation ON public.core_context_event (operation_id) WHERE operation_id IS NOT NULL');
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS ix_context_event_pending ON public.core_context_event (playthrough_id, gamets, gametm, id) '
            . "WHERE reference_state = 'pending'"
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS ix_context_event_unclaimed ON public.core_context_event (id) WHERE recorded_hook_claimed = false');

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_context_reference_slot ('
            . 'event_id BIGINT NOT NULL CONSTRAINT core_context_reference_slot_event_fk REFERENCES public.core_context_event (id) ON DELETE CASCADE, '
            . "slot_field TEXT NOT NULL CONSTRAINT core_context_reference_slot_field_check CHECK (slot_field IN ('characters_present', 'party', 'subjects')), "
            . 'slot_index INTEGER NOT NULL CONSTRAINT core_context_reference_slot_index_check CHECK (slot_index >= 0), '
            . 'role TEXT NOT NULL, '
            . 'raw_state TEXT NOT NULL CONSTRAINT core_context_reference_slot_raw_state_check '
            . "CHECK (raw_state IN ('bound', 'pending_registration', 'unresolved', 'player', 'world')), "
            . 'raw_rid TEXT DEFAULT NULL, raw_plugin TEXT DEFAULT NULL, raw_refid TEXT DEFAULT NULL, '
            . 'binding_id UUID DEFAULT NULL, registration_operation_id UUID DEFAULT NULL, player_context_revision BIGINT DEFAULT NULL, '
            . 'state TEXT NOT NULL CONSTRAINT core_context_reference_slot_state_check '
            . "CHECK (state IN ('pending', 'bound', 'resolved', 'player', 'world', 'stale', 'unresolved', 'stale_load', "
            . "'registration_receipt_missing_after_settle')), "
            . 'resolved_binding_id UUID DEFAULT NULL, resolved_assignment_id UUID DEFAULT NULL, '
            . 'resolved_assignment_revision BIGINT DEFAULT NULL, resolved_character_id INTEGER DEFAULT NULL, '
            . 'resolution_load_generation BIGINT DEFAULT NULL, resolution_client_load_id UUID DEFAULT NULL, '
            . 'reason TEXT DEFAULT NULL, resolved_at TIMESTAMP(0) WITHOUT TIME ZONE DEFAULT NULL, '
            . 'PRIMARY KEY (event_id, slot_field, slot_index)'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS ix_reference_slot_pending_op ON public.core_context_reference_slot '
            . "(registration_operation_id, event_id) WHERE state = 'pending'"
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_context_ingest_receipt ('
            . 'operation_id UUID NOT NULL, '
            . "carrier TEXT NOT NULL CONSTRAINT core_context_ingest_receipt_carrier_check CHECK (carrier IN ('context_event', 'physical_fact')), "
            . 'request_hash TEXT NOT NULL, playthrough_id UUID NOT NULL, '
            . 'load_generation BIGINT NOT NULL CONSTRAINT core_context_ingest_receipt_generation_check CHECK (load_generation >= 0), '
            . 'client_load_id UUID NOT NULL, '
            . "outcome TEXT NOT NULL CONSTRAINT core_context_ingest_receipt_outcome_check CHECK (outcome IN ('recorded', 'ignored', 'refused')), "
            . 'original_event_id BIGINT DEFAULT NULL, '
            . 'event_id BIGINT DEFAULT NULL CONSTRAINT core_context_ingest_receipt_event_fk REFERENCES public.core_context_event (id) ON DELETE SET NULL, '
            . 'original_result JSONB NOT NULL, '
            . 'created_at TIMESTAMP(0) WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_context_ingest_receipt_recorded_check '
            . "CHECK (NOT (carrier = 'context_event' AND outcome = 'recorded') OR original_event_id IS NOT NULL), "
            . 'PRIMARY KEY (operation_id)'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS ix_context_ingest_receipt_event ON public.core_context_ingest_receipt (event_id) '
            . 'WHERE event_id IS NOT NULL'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_physical_observation ('
            . 'operation_id UUID NOT NULL, '
            . "subject_slot TEXT NOT NULL CONSTRAINT core_physical_observation_slot_check CHECK (subject_slot IN ('actor', 'from', 'to')), "
            . 'kind TEXT NOT NULL CONSTRAINT core_physical_observation_kind_check '
            . "CHECK (kind IN ('inventory_snapshot', 'item_transfer', 'equip_change')), "
            . "subject_kind TEXT NOT NULL CONSTRAINT core_physical_observation_subject_kind_check CHECK (subject_kind IN ('actor', 'player')), "
            . 'binding_id UUID DEFAULT NULL, assignment_id UUID DEFAULT NULL, '
            . 'assignment_revision BIGINT DEFAULT NULL, character_id INTEGER DEFAULT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'load_generation BIGINT NOT NULL CONSTRAINT core_physical_observation_generation_check CHECK (load_generation >= 0), '
            . 'client_load_id UUID NOT NULL, player_context_revision BIGINT DEFAULT NULL, '
            . 'raw_state TEXT DEFAULT NULL, registration_operation_id UUID DEFAULT NULL, '
            . "resolution TEXT NOT NULL CONSTRAINT core_physical_observation_resolution_check CHECK (resolution IN ('bound', 'registration_receipt', 'player')), "
            . 'refresh_operation_id UUID DEFAULT NULL, '
            . 'first_seq BIGINT NOT NULL, '
            . 'capture_seq BIGINT NOT NULL CONSTRAINT core_physical_observation_capture_seq_check CHECK (capture_seq > 0), '
            . 'captured_gamets BIGINT NOT NULL, captured_gametm BIGINT DEFAULT NULL, '
            . 'payload JSONB NOT NULL, coverage JSONB DEFAULT NULL, payload_hash TEXT NOT NULL, '
            . 'seq_owner BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'context_event_id BIGINT DEFAULT NULL CONSTRAINT core_physical_observation_event_fk '
            . 'REFERENCES public.core_context_event (id) ON DELETE SET NULL, '
            . 'recorded_at TIMESTAMP(0) WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_physical_observation_first_seq_check CHECK (first_seq >= 1 AND first_seq <= capture_seq), '
            . 'CONSTRAINT core_physical_observation_kind_shape_check CHECK ('
            . "((kind = 'inventory_snapshot' AND subject_kind = 'actor' AND refresh_operation_id IS NOT NULL) "
            . "OR (kind <> 'inventory_snapshot' AND refresh_operation_id IS NULL)) "
            . "AND ((subject_kind = 'actor' AND binding_id IS NOT NULL AND assignment_id IS NOT NULL AND assignment_revision IS NOT NULL "
            . 'AND character_id IS NOT NULL AND player_context_revision IS NULL) '
            . "OR (subject_kind = 'player' AND binding_id IS NULL AND player_context_revision IS NOT NULL))), "
            . 'PRIMARY KEY (operation_id, subject_slot)'
            . ')'
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS ux_physical_capture_slot ON public.core_physical_observation '
            . '(client_load_id, capture_seq, subject_slot)'
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS ux_physical_capture_owner ON public.core_physical_observation '
            . '(client_load_id, capture_seq) WHERE seq_owner'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS ix_physical_actor_seq ON public.core_physical_observation '
            . "(binding_id, kind, capture_seq DESC) WHERE subject_kind = 'actor'"
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS ux_physical_player_seq ON public.core_physical_observation '
            . "(playthrough_id, load_generation, client_load_id, kind, capture_seq, subject_slot) WHERE subject_kind = 'player'"
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS ix_physical_observation_context_event ON public.core_physical_observation (context_event_id) '
            . 'WHERE context_event_id IS NOT NULL'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_inventory_observation_state ('
            . 'binding_id UUID NOT NULL CONSTRAINT core_inventory_observation_state_binding_fk '
            . 'REFERENCES public.core_actor_binding (binding_id), '
            . 'highwater_capture_seq BIGINT NOT NULL DEFAULT 0, '
            . 'equipment_highwater_capture_seq BIGINT NOT NULL DEFAULT 0, '
            . 'latest_snapshot_operation_id UUID DEFAULT NULL, latest_refresh_operation_id UUID DEFAULT NULL, '
            . 'PRIMARY KEY (binding_id)'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_inventory_refresh ('
            . 'operation_id UUID NOT NULL, binding_id UUID NOT NULL, request_hash TEXT NOT NULL, '
            . 'status TEXT NOT NULL CONSTRAINT core_inventory_refresh_status_check '
            . "CHECK (status IN ('pending', 'accepted', 'superseded', 'cancelled', 'failed')), "
            . 'receipt JSONB DEFAULT NULL, '
            . 'PRIMARY KEY (operation_id)'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS ix_inventory_refresh_pending ON public.core_inventory_refresh (binding_id) '
            . "WHERE status = 'pending'"
        );
    }

    /**
     * Refuses to run: dropping immutable observations, receipts or slots would silently lose evidence.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Version20261105180000 cannot be reverted: physical observations, receipts and reference slots are immutable evidence.'
        );
    }

    /**
     * Adds a named CHECK constraint when it is missing, then validates it for existing rows.
     */
    private function addCheck(string $table, string $name, string $condition): void
    {
        $this->addSql(
            'DO $$ BEGIN '
            . "IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = '{$name}') THEN "
            . "ALTER TABLE public.{$table} ADD CONSTRAINT {$name} CHECK ({$condition}) NOT VALID; "
            . 'END IF; END $$'
        );
        $this->addSql("ALTER TABLE public.{$table} VALIDATE CONSTRAINT {$name}");
    }
}
