<?php

/**
 * Adds core_npc_private_thought, the private thought an NPC kept about one of its own dialogue lines.
 *
 * Each row belongs to one dialogue event (its primary key) and goes with it:
 * the foreign key cascades, so a rollback, prune or delete of the event
 * removes its thought. A request keeps at most one thought per owner. The
 * table has no entity, so no edit API, search, extension payload or event
 * projection reads it; only PrivateThoughtDAO does.
 *
 * A thought may be attached while its line is still pending. When that line
 * then closes as anything but heard (spoken, confirmed by the game and
 * reported as played, which means the line started or was shown), a trigger
 * deletes the thought in the same statement and transaction as the close.
 * This covers every cancel route and assumed or interrupted lines without a
 * change to their callers. The trigger only fires when an update names
 * dialogue_status and the row leaves pending, so other event updates never
 * run it.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125121500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_npc_private_thought and the trigger that drops thoughts of lines closed unheard';
    }

    /**
     * Creates the table and the purge trigger; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_npc_private_thought ('
            . 'event_id BIGINT NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'request_id TEXT NOT NULL, '
            . 'owner_character_id INTEGER NOT NULL, '
            . 'owner_name TEXT NOT NULL, '
            . 'thought TEXT NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_npc_private_thought_pkey PRIMARY KEY (event_id), '
            . 'CONSTRAINT core_npc_private_thought_event_fk FOREIGN KEY (event_id) '
            . 'REFERENCES public.core_context_event (id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_npc_private_thought_request_key UNIQUE (playthrough_id, request_id, owner_character_id), '
            . "CONSTRAINT core_npc_private_thought_owner_check CHECK (owner_character_id > 0 AND owner_name <> '' AND request_id <> ''), "
            . 'CONSTRAINT core_npc_private_thought_text_check CHECK (char_length(thought) BETWEEN 1 AND 600)'
            . ')'
        );

        // A line that leaves pending without being heard loses its thought, in the closing statement's transaction.
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_npc_private_thought_purge_unheard() RETURNS trigger LANGUAGE plpgsql AS $$ '
            . 'BEGIN DELETE FROM public.core_npc_private_thought WHERE event_id = NEW.id; RETURN NULL; END $$'
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_npc_private_thought_purge_unheard ON public.core_context_event');
        $this->addSql(
            'CREATE TRIGGER core_npc_private_thought_purge_unheard '
            . 'AFTER UPDATE OF dialogue_status ON public.core_context_event FOR EACH ROW '
            . "WHEN (OLD.dialogue_status = 'pending' AND NEW.dialogue_status IS DISTINCT FROM 'pending' "
            . "AND NOT (NEW.dialogue_status IS NOT DISTINCT FROM 'spoken' "
            . "AND (NEW.context_metadata ->> 'speech_confirmation') IS NOT DISTINCT FROM 'confirmed' "
            . "AND (NEW.context_metadata ->> 'reason') IS NOT DISTINCT FROM 'played')) "
            . 'EXECUTE FUNCTION core_npc_private_thought_purge_unheard()'
        );
    }

    /**
     * Drops the trigger and its function, then the table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TRIGGER IF EXISTS core_npc_private_thought_purge_unheard ON public.core_context_event');
        $this->addSql('DROP FUNCTION IF EXISTS core_npc_private_thought_purge_unheard()');
        $this->addSql('DROP TABLE IF EXISTS public.core_npc_private_thought');
    }
}
