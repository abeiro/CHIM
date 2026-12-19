<?php

/**
 * Admits the two narrator NPC actions to the shared receipt table and adds their ledger.
 *
 * narrator_teleport_npc and narrator_spawn_npc are narrator actions like the first three: their receipts name the
 * player and no character, so the character check of core_action_receipt allows a null character for all five.
 * When the table still has an action list check, the two names are added to it; when the check is absent (the code
 * owns the list), none is created. core_narrator_npc_action holds one row per applied NPC move and per
 * narrator-made character: the caps, the per-NPC cooldown and the provenance (narrator, idea, time) read it.
 * Running this again changes nothing. Rollback is refused: it would drop the provenance of narrator-made NPCs.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270301100000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow narrator NPC action receipts and add core_narrator_npc_action';
    }

    /**
     * Widens both receipt checks, then creates the ledger table.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(<<<'SQL'
            DO $$
            DECLARE allowed text;
            BEGIN
                SELECT pg_get_expr(conbin, conrelid) INTO allowed FROM pg_constraint
                WHERE conrelid = 'core_action_receipt'::regclass AND conname = 'core_action_receipt_action';
                IF allowed IS NOT NULL AND position('narrator_spawn_npc' IN allowed) = 0 THEN
                    ALTER TABLE core_action_receipt DROP CONSTRAINT core_action_receipt_action;
                    EXECUTE format('ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_action CHECK ((%s)
                        OR action IN (''narrator_teleport_npc'',''narrator_spawn_npc''))', allowed);
                END IF;
            END $$;
            SQL);
        $this->addSql('ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_character');
        $this->addSql(
            'ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_character CHECK ('
            // Spelled out with IS NOT NULL: a CHECK that evaluates to NULL passes, so a bare range would admit any null.
            . '(character_id IS NOT NULL AND character_id BETWEEN 1 AND 2147483647) OR (character_id IS NULL AND action IN ('
            . "'narrator_spawn_item', 'narrator_give_gold', 'narrator_teleport', 'narrator_teleport_npc', 'narrator_spawn_npc')))"
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_narrator_npc_action ('
            . 'id BIGSERIAL PRIMARY KEY, '
            . 'playthrough_id UUID NOT NULL, '
            . 'action TEXT NOT NULL, '
            . 'action_message_id BIGINT NOT NULL, '
            . 'character_id INTEGER NOT NULL REFERENCES core_npc (character_id) ON DELETE CASCADE, '
            . 'narrator_id UUID NOT NULL, '
            . 'narrator_name TEXT NOT NULL, '
            . 'idea TEXT DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT now(), '
            . 'CONSTRAINT core_narrator_npc_action_message UNIQUE (action_message_id), '
            . "CONSTRAINT core_narrator_npc_action_action CHECK (action IN ('narrator_teleport_npc', 'narrator_spawn_npc')), "
            . 'CONSTRAINT core_narrator_npc_action_idea CHECK (idea IS NULL OR length(idea) <= 300)'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_narrator_npc_action_playthrough '
            . 'ON core_narrator_npc_action (playthrough_id, action, created_at)'
        );
    }

    /**
     * Refuses: the provenance of narrator-made NPCs would be lost.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Removing core_narrator_npc_action would discard where narrator-made NPCs came from.');
    }
}
