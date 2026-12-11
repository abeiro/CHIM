<?php

/**
 * Copies each NPC's legacy metadata.tts_filter_preset into core_npc.voicefilter.
 *
 * The column is now the only place a voice filter is read from. Only a
 * voicefilter that is SQL NULL is filled, and only from a legacy value that
 * is a JSON string, copied exactly (dialogue normalizes it when read). Any
 * non-NULL voicefilter, including '' and 'none', is kept. Saved NPC copies in
 * core_npc_history get the same: a copy whose state has no voicefilter, or a
 * JSON null one, takes its own legacy string, so loading an older save
 * restores the filter it had. A copy with no voicefilter key and no such
 * string gets an explicit JSON null, since loading a state without the key
 * would keep the NPC's current filter where the copy had none; a non-null
 * stored voicefilter, malformed or not, is kept. Changed copies have their
 * state_hash recomputed, as in Version20261103120000. metadata itself is not changed, so the legacy key
 * stays for rollback and audit but is never read.
 *
 * Rerunning cannot bring back a cleared filter: Doctrine runs the step once,
 * and the editor stores a clear as 'none', never NULL, so a later run (after
 * a down, say) fills only rows nobody has set since.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261106170000 extends AbstractMigration
{
    /**
     * Fills NULL voice filters of NPCs and their saved copies from the legacy metadata string.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "UPDATE public.core_npc SET voicefilter = metadata ->> 'tts_filter_preset' "
            . "WHERE voicefilter IS NULL AND jsonb_typeof(metadata) = 'object' "
            . "AND jsonb_typeof(metadata -> 'tts_filter_preset') = 'string'"
        );
        $this->addSql(
            "UPDATE public.core_npc_history SET state = jsonb_set(state, '{voicefilter}', state -> 'metadata' -> 'tts_filter_preset'), "
            . "state_hash = md5(jsonb_set(state, '{voicefilter}', state -> 'metadata' -> 'tts_filter_preset')::text) "
            . "WHERE jsonb_typeof(state) = 'object' AND COALESCE(jsonb_typeof(state -> 'voicefilter'), 'null') = 'null' "
            . "AND jsonb_typeof(state -> 'metadata') = 'object' "
            . "AND jsonb_typeof(state -> 'metadata' -> 'tts_filter_preset') = 'string'"
        );
        // A copy still without the key had no filter; JSON null makes loading it clear the filter instead of keeping the current one.
        $this->addSql(
            "UPDATE public.core_npc_history SET state = jsonb_set(state, '{voicefilter}', 'null'::jsonb), "
            . "state_hash = md5(jsonb_set(state, '{voicefilter}', 'null'::jsonb)::text) "
            . "WHERE jsonb_typeof(state) = 'object' AND state -> 'voicefilter' IS NULL"
        );
    }

    /**
     * Leaves the data as it is: a copied filter cannot be told from one chosen later, and metadata still holds the legacy value.
     */
    public function down(Schema $schema): void
    {
    }
}
