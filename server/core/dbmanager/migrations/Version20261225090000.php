<?php

/**
 * Narrows the shared context memories stored before memories had one owner to the NPCs who heard the whole window.
 *
 * The memory-context worker now gives every memory to one NPC, built only from
 * the events that NPC saw. Older context memories have no owner and list
 * everyone who was in the window at any point, so an NPC that arrived late
 * remembered what was said before it came. This keeps in character_ids only
 * the NPCs present at every spoken line of the window (dialogue and menu
 * lines by presence, Background Life conversations by presence or party).
 * A memory nobody heard whole is kept but remembered by nobody. Quest progress
 * memories already list only the followers who learned them and are left
 * alone, as are memories whose window endpoints no longer exist.
 *
 * Running it again changes nothing. It cannot be undone.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261225090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Limit older shared context memories to the NPCs who heard the whole window';
    }

    /**
     * Drops from each older shared context memory the NPCs that missed a spoken line of its window.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            UPDATE core_memory m SET character_ids = COALESCE((
                SELECT jsonb_agg(x.c ORDER BY x.ord) FROM jsonb_array_elements(m.character_ids) WITH ORDINALITY AS x(c, ord)
                WHERE NOT EXISTS (
                    SELECT 1 FROM core_context_event f
                    JOIN core_context_event l ON l.id = m.source_id_to AND l.playthrough_id = m.playthrough_id
                    JOIN core_context_event e ON e.playthrough_id = m.playthrough_id
                        AND (e.gamets, e.gametm, e.id) BETWEEN (f.gamets, f.gametm, f.id) AND (l.gamets, l.gametm, l.id)
                    WHERE f.id = m.source_id_from AND f.playthrough_id = m.playthrough_id
                        AND e.expires_gamets IS NULL AND (e.dialogue_status IS NULL OR e.dialogue_status = 'spoken')
                        AND (
                            (e.event_type IN ('dialogue', 'menu_dialogue')
                                AND NOT e.characters_present @> jsonb_build_array(jsonb_build_object('character_id', x.c)))
                            OR (e.event_type = 'bgl.conversation'
                                AND NOT e.characters_present @> jsonb_build_array(jsonb_build_object('character_id', x.c))
                                AND NOT e.party @> jsonb_build_array(jsonb_build_object('character_id', x.c)))
                        )
                )
            ), '[]'::jsonb)
            WHERE m.source_type = 'context' AND m.owner_character_id IS NULL AND m.status <> 'skipped'
                AND m.tags <> 'quest-progress' AND jsonb_typeof(m.character_ids) = 'array'
                AND EXISTS (SELECT 1 FROM core_context_event f WHERE f.id = m.source_id_from AND f.playthrough_id = m.playthrough_id)
                AND EXISTS (SELECT 1 FROM core_context_event l WHERE l.id = m.source_id_to AND l.playthrough_id = m.playthrough_id)
            SQL);
    }

    /**
     * Refuses: the NPCs removed from the older memories are not known any more.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Older shared memories were narrowed to the NPCs who heard them; restore a backup to go back.');
    }
}
