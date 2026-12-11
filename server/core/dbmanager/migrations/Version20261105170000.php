<?php

/**
 * Adds the B2 subject identity schema: sticky registration protocol, actor assignments and bindings, narrators, player membership.
 *
 * Protocol 1 is the current registration; protocol 2 is reserved for
 * registration bound to a load, which only a later server shipped together
 * with correlated pending-reference resolution may switch on. This server
 * never writes 2 and refuses loads once a database already holds it.
 *
 * core_npc stays the only character owner and core_npc_actor the only current
 * map from a placed actor to its character. Assignments and bindings are
 * immutable evidence; the history tables are discardable save history kept
 * per playthrough like core_npc_history. No table references core_npc or
 * core_npc_actor with a foreign key, so deleting a character never deletes
 * evidence or authored relationships; a missing owner resolves unavailable.
 *
 * Every statement only adds what is missing, so fresh, repeated and partial
 * runs, and runs after Version20261105230000, are harmless. Existing current
 * map rows get one baseline assignment each, without inventing earlier owners.
 * Save points written before this migration stay unmarked (legacy).
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105170000 extends AbstractMigration
{
    /**
     * Adds the columns, tables, constraints and baseline assignments that are missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_timeline_control ADD COLUMN IF NOT EXISTS registration_protocol SMALLINT NOT NULL DEFAULT 1');
        $this->addCheck('core_timeline_control', 'core_timeline_control_registration_protocol', 'registration_protocol IN (1, 2)');

        $this->addSql('ALTER TABLE public.core_save_point ADD COLUMN IF NOT EXISTS identity_snapshot_version SMALLINT DEFAULT NULL');
        $this->addCheck('core_save_point', 'core_save_point_identity_snapshot_version_check', 'identity_snapshot_version IS NULL OR identity_snapshot_version >= 1');

        $this->addSql('ALTER TABLE public.core_playthrough ADD COLUMN IF NOT EXISTS player_character_id INTEGER DEFAULT NULL');
        $this->addSql('ALTER TABLE public.core_playthrough ADD COLUMN IF NOT EXISTS player_context_revision BIGINT NOT NULL DEFAULT 0');
        $this->addCheck('core_playthrough', 'core_playthrough_player_context_revision_check', 'player_context_revision >= 0');

        $this->addSql('ALTER TABLE public.core_npc_actor ADD COLUMN IF NOT EXISTS assignment_id UUID DEFAULT NULL');
        $this->addSql('ALTER TABLE public.core_npc_actor ADD COLUMN IF NOT EXISTS assignment_revision BIGINT DEFAULT NULL');
        $this->addCheck('core_npc_actor', 'core_npc_actor_assignment_revision_check', 'assignment_revision IS NULL OR assignment_revision >= 1');

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_actor_assignment ('
            . 'assignment_id UUID NOT NULL, playthrough_id UUID DEFAULT NULL, '
            . 'plugin VARCHAR(255) NOT NULL, refid VARCHAR(16) NOT NULL, character_id INTEGER DEFAULT NULL, '
            . 'previous_assignment_id UUID DEFAULT NULL, '
            . 'revision BIGINT NOT NULL CONSTRAINT core_actor_assignment_revision_check CHECK (revision >= 1), '
            . 'reason TEXT NOT NULL, gamets BIGINT DEFAULT NULL, '
            . 'accepted_generation BIGINT NOT NULL CONSTRAINT core_actor_assignment_generation_check CHECK (accepted_generation >= 0), '
            . 'created_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (assignment_id)'
            . ')'
        );
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_actor_assignment_key_revision_idx ON public.core_actor_assignment (plugin, refid, revision)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_actor_assignment_previous_idx ON public.core_actor_assignment (previous_assignment_id)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_actor_assignment_character_idx ON public.core_actor_assignment (character_id)');

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_actor_binding ('
            . 'binding_id UUID NOT NULL, playthrough_id UUID NOT NULL, '
            . 'load_generation BIGINT NOT NULL CONSTRAINT core_actor_binding_generation_check CHECK (load_generation >= 0), '
            . 'client_load_id UUID NOT NULL, plugin VARCHAR(255) NOT NULL, refid VARCHAR(16) NOT NULL, rid VARCHAR(16) NOT NULL, '
            . 'assignment_id UUID NOT NULL, '
            . 'assignment_revision BIGINT NOT NULL CONSTRAINT core_actor_binding_revision_check CHECK (assignment_revision >= 1), '
            . 'character_id INTEGER NOT NULL, '
            . 'accepted_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (binding_id)'
            . ')'
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_actor_binding_fence_key_idx ON public.core_actor_binding '
            . '(playthrough_id, load_generation, client_load_id, plugin, refid, assignment_id)'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_actor_binding_key_idx ON public.core_actor_binding (plugin, refid)');

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_npc_actor_history ('
            . 'playthrough_id UUID NOT NULL, plugin VARCHAR(255) NOT NULL, refid VARCHAR(16) NOT NULL, saved_gamets BIGINT NOT NULL, '
            . 'assignment_id UUID DEFAULT NULL, present BOOLEAN NOT NULL, state_hash TEXT NOT NULL, state JSONB NOT NULL, '
            . 'PRIMARY KEY (playthrough_id, plugin, refid, saved_gamets)'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_actor_history_saved_idx ON public.core_npc_actor_history (playthrough_id, saved_gamets)');

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_persona ('
            . 'persona_id UUID NOT NULL, playthrough_id UUID NOT NULL, '
            . "kind TEXT NOT NULL CONSTRAINT core_persona_kind_check CHECK (kind IN ('narrator')), "
            . 'character_id INTEGER NOT NULL, display_name TEXT NOT NULL, created_gamets BIGINT DEFAULT NULL, '
            . 'active_state BOOLEAN NOT NULL DEFAULT FALSE, deleted BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'context_revision BIGINT NOT NULL DEFAULT 0 CONSTRAINT core_persona_context_revision_check CHECK (context_revision >= 0), '
            . 'enabled BOOLEAN NOT NULL DEFAULT FALSE, commentary_enabled BOOLEAN NOT NULL DEFAULT FALSE, '
            . "observation_policy JSONB NOT NULL DEFAULT '{}', action_policy JSONB NOT NULL DEFAULT '{}', "
            . 'created_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (persona_id)'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_persona_playthrough_idx ON public.core_persona (playthrough_id)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_persona_character_idx ON public.core_persona (character_id)');

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_persona_history ('
            . 'playthrough_id UUID NOT NULL, persona_id UUID NOT NULL, saved_gamets BIGINT NOT NULL, '
            . 'state_hash TEXT NOT NULL, state JSONB NOT NULL, '
            . 'PRIMARY KEY (playthrough_id, persona_id, saved_gamets)'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_player_membership_history ('
            . 'playthrough_id UUID NOT NULL, saved_gamets BIGINT NOT NULL, character_id INTEGER DEFAULT NULL, '
            . 'PRIMARY KEY (playthrough_id, saved_gamets)'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_registration_operation ('
            . 'operation_id UUID NOT NULL, request_hash TEXT NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'load_generation BIGINT NOT NULL CONSTRAINT core_registration_operation_generation_check CHECK (load_generation >= 0), '
            . 'client_load_id UUID NOT NULL, '
            . 'requested_protocol SMALLINT NOT NULL CONSTRAINT core_registration_operation_requested_check CHECK (requested_protocol IN (1, 2)), '
            . 'negotiated_protocol SMALLINT NOT NULL CONSTRAINT core_registration_operation_negotiated_check CHECK (negotiated_protocol IN (1, 2)), '
            . 'result JSONB NOT NULL, binding_id UUID DEFAULT NULL, '
            . 'created_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (operation_id)'
            . ')'
        );

        // One baseline assignment per current map row that has none; earlier owners are unknown and not invented.
        $this->addSql(
            'WITH pending AS ('
            . 'SELECT a.plugin, a.refid, a.character_id, gen_random_uuid() AS assignment_id, '
            . '(SELECT x.assignment_id FROM public.core_actor_assignment x WHERE x.plugin = a.plugin AND x.refid = a.refid '
            . 'ORDER BY x.revision DESC LIMIT 1) AS previous_id, '
            . 'COALESCE((SELECT MAX(x.revision) FROM public.core_actor_assignment x WHERE x.plugin = a.plugin AND x.refid = a.refid), 0) + 1 AS revision '
            . 'FROM public.core_npc_actor a WHERE a.assignment_id IS NULL'
            . '), inserted AS ('
            . 'INSERT INTO public.core_actor_assignment (assignment_id, playthrough_id, plugin, refid, character_id, '
            . 'previous_assignment_id, revision, reason, gamets, accepted_generation, created_at) '
            . 'SELECT p.assignment_id, (SELECT playthrough_id FROM public.core_playthrough WHERE active), p.plugin, p.refid, '
            . "p.character_id, p.previous_id, p.revision, 'migration_baseline', NULL, "
            . 'COALESCE((SELECT load_generation FROM public.core_timeline_control WHERE control_id = 1), 0), NOW() FROM pending p '
            . 'RETURNING assignment_id, plugin, refid, revision'
            . ') UPDATE public.core_npc_actor a SET assignment_id = i.assignment_id, assignment_revision = i.revision '
            . 'FROM inserted i WHERE a.plugin = i.plugin AND a.refid = i.refid'
        );
    }

    /**
     * Refuses to run: dropping the protocol or the immutable evidence would silently downgrade or lose history.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Version20261105170000 cannot be reverted: the registration protocol is sticky and assignments are immutable evidence.'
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
