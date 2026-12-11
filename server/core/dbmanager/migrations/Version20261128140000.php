<?php

/**
 * Gives NPC runtime history and the parked runtime to the playthrough that owns them.
 *
 * core_npc_history was one timeline: a switch deleted every copy. Existing
 * copies are still that one timeline, so they belong to the active
 * playthrough when there is exactly one. Any other copy is not assigned.
 * The new history contains only the runtime fields a load puts back. The old
 * history remains intact for offline migration tooling and recovery. core_npc_runtime is
 * seeded from the live rows of that same active playthrough only.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128140000 extends AbstractMigration
{
    // Runtime documents a load applies. Authored profile columns and metadata.settings are not part of it.
    private const EXTENDED_KEYS = "('middle_term_memory', 'dynamic_biography', 'state', 'inventory', 'factions')";

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Keep NPC runtime history and parked runtime per playthrough, and backfill only the active timeline';
    }

    /**
     * Creates playthrough-owned stores and copies the active timeline into them.
     */
    public function up(Schema $schema): void
    {
        $extended = self::EXTENDED_KEYS;
        $runtime = 'jsonb_build_object('
            . "'created_gamets', n.created_gamets, 'gamets_last_updated', n.gamets_last_updated, "
            . "'metadata', jsonb_strip_nulls(jsonb_build_object("
            . "'active', CASE WHEN jsonb_typeof(n.metadata) = 'object' THEN n.metadata->'active' ELSE NULL END, "
            . "'activation_reason', CASE WHEN jsonb_typeof(n.metadata) = 'object' THEN n.metadata->'activation_reason' ELSE NULL END)), "
            . "'extended_data', (SELECT COALESCE(jsonb_object_agg(e.key, e.value), '{}'::jsonb) FROM jsonb_each("
            . "CASE WHEN jsonb_typeof(n.extended_data) = 'object' THEN n.extended_data ELSE '{}'::jsonb END) e "
            . "WHERE e.key IN {$extended}), "
            . "'extensions_data', CASE WHEN jsonb_typeof(n.extensions_data) = 'object' THEN n.extensions_data ELSE 'null'::jsonb END)";
        $legacy = 'jsonb_build_object('
            . "'created_gamets', state->'created_gamets', 'gamets_last_updated', state->'gamets_last_updated', "
            . "'metadata', jsonb_strip_nulls(jsonb_build_object("
            . "'active', state->'metadata'->'active', 'activation_reason', state->'metadata'->'activation_reason')), "
            . "'extended_data', (SELECT COALESCE(jsonb_object_agg(e.key, e.value), '{}'::jsonb) FROM jsonb_each("
            . "CASE WHEN jsonb_typeof(state->'extended_data') = 'object' THEN state->'extended_data' ELSE '{}'::jsonb END) e "
            . "WHERE e.key IN {$extended}), "
            . "'extensions_data', CASE WHEN jsonb_typeof(state->'extensions_data') = 'object' THEN state->'extensions_data' ELSE 'null'::jsonb END)";

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_npc_runtime ('
            . 'playthrough_id UUID NOT NULL, character_id INTEGER NOT NULL, state_hash TEXT NOT NULL, state JSONB NOT NULL, '
            . 'PRIMARY KEY (playthrough_id, character_id), '
            . 'CONSTRAINT core_npc_runtime_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES public.core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_npc_runtime_npc_fk FOREIGN KEY (character_id) '
            . 'REFERENCES public.core_npc (character_id) ON DELETE CASCADE)'
        );

        $this->addSql(
            'CREATE TABLE public.core_npc_runtime_history ('
            . 'playthrough_id UUID NOT NULL REFERENCES public.core_playthrough ON DELETE CASCADE, '
            . 'character_id INTEGER NOT NULL REFERENCES public.core_npc ON DELETE CASCADE, '
            . 'saved_gamets BIGINT NOT NULL, state_hash TEXT NOT NULL, state JSONB NOT NULL, '
            . 'PRIMARY KEY (playthrough_id, character_id, saved_gamets))'
        );
        $this->addSql(
            'CREATE INDEX core_npc_runtime_history_playthrough_saved_idx '
            . 'ON public.core_npc_runtime_history (playthrough_id, saved_gamets)'
        );
        // The old timeline kept history only for the active playthrough. Preserve the source rows for offline tooling and recovery.
        $this->addSql(
            'INSERT INTO public.core_npc_runtime_history (playthrough_id, character_id, saved_gamets, state_hash, state) '
            . "SELECT p.playthrough_id, h.character_id, h.saved_gamets, md5(({$legacy})::text), {$legacy} "
            . 'FROM public.core_npc_history h CROSS JOIN public.core_playthrough p WHERE p.active'
        );
        $this->addSql(
            'INSERT INTO public.core_npc_runtime (playthrough_id, character_id, state_hash, state) '
            . "SELECT p.playthrough_id, n.character_id, md5(({$runtime})::text), {$runtime} "
            . 'FROM public.core_npc n CROSS JOIN public.core_playthrough p '
            . 'WHERE p.active AND (SELECT COUNT(*) FROM public.core_playthrough WHERE active) = 1 '
            . 'ON CONFLICT (playthrough_id, character_id) DO NOTHING'
        );
    }

    /** Refuse to discard independent histories when downgrading the schema. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Downgrading would drop per-playthrough NPC history.');
    }
}
