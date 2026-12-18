<?php

/**
 * Lets a one-time Stay be a meeting with the player, and keeps what became of it.
 *
 * core_npc_schedule gains meeting ('player' now; 'npc' is reserved for meetups between NPCs), meeting_outcome
 * ('met', 'no_show' or 'npc_missed') and meeting_outcome_at (the game time it was decided).
 * core_npc_schedule_occurrence gains seen_at (when the run first saw the NPC holding the Stay at its marker) and
 * left_at (when that run ended before the Stay was complete), and
 * follower_at (when the game ended the occurrence because the NPC was following the player), so a meeting decided
 * after its run has ended still has that evidence. All are nullable, so the routine and occurrence snapshots of
 * older save marks still restore through jsonb_populate_record(set). The checks are written so that none of them
 * can pass by evaluating to NULL. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270217130000 extends AbstractMigration
{
    /** Names the change in server status. */
    public function getDescription(): string
    {
        return 'Let NPC schedules be meetings with the player and keep their outcome';
    }

    /** Adds the meeting columns, then each check only when it is missing. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_schedule ADD COLUMN IF NOT EXISTS meeting VARCHAR(8) NULL');
        $this->addSql('ALTER TABLE core_npc_schedule ADD COLUMN IF NOT EXISTS meeting_outcome VARCHAR(12) NULL');
        $this->addSql('ALTER TABLE core_npc_schedule ADD COLUMN IF NOT EXISTS meeting_outcome_at BIGINT NULL');
        $this->addSql('ALTER TABLE core_npc_schedule_occurrence ADD COLUMN IF NOT EXISTS seen_at BIGINT NULL');
        $this->addSql('ALTER TABLE core_npc_schedule_occurrence ADD COLUMN IF NOT EXISTS left_at BIGINT NULL');
        $this->addSql('ALTER TABLE core_npc_schedule_occurrence ADD COLUMN IF NOT EXISTS follower_at BIGINT NULL');
        $this->addSql(<<<'SQL'
            DO $$
            BEGIN
                IF NOT EXISTS (SELECT 1 FROM pg_constraint
                    WHERE conrelid = 'core_npc_schedule'::regclass AND conname = 'core_npc_schedule_meeting_check') THEN
                    ALTER TABLE core_npc_schedule ADD CONSTRAINT core_npc_schedule_meeting_check CHECK (
                        meeting IS NULL
                        OR (meeting IN ('player', 'npc') AND kind = 'stay' AND recurrence LIKE 'once:%'));
                END IF;
                IF NOT EXISTS (SELECT 1 FROM pg_constraint
                    WHERE conrelid = 'core_npc_schedule'::regclass AND conname = 'core_npc_schedule_meeting_outcome_check') THEN
                    ALTER TABLE core_npc_schedule ADD CONSTRAINT core_npc_schedule_meeting_outcome_check CHECK (
                        (meeting_outcome IS NULL AND meeting_outcome_at IS NULL)
                        OR (meeting IS NOT NULL AND meeting_outcome IS NOT NULL AND meeting_outcome_at IS NOT NULL
                            AND meeting_outcome IN ('met', 'no_show', 'npc_missed') AND meeting_outcome_at >= 0));
                END IF;
            END $$;
            SQL);
    }

    /** Drops the checks and the columns; meeting rows become plain one-time stays. */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_schedule_occurrence DROP COLUMN IF EXISTS follower_at');
        $this->addSql('ALTER TABLE core_npc_schedule_occurrence DROP COLUMN IF EXISTS left_at');
        $this->addSql('ALTER TABLE core_npc_schedule_occurrence DROP COLUMN IF EXISTS seen_at');
        $this->addSql('ALTER TABLE core_npc_schedule DROP CONSTRAINT IF EXISTS core_npc_schedule_meeting_outcome_check');
        $this->addSql('ALTER TABLE core_npc_schedule DROP CONSTRAINT IF EXISTS core_npc_schedule_meeting_check');
        $this->addSql('ALTER TABLE core_npc_schedule DROP COLUMN IF EXISTS meeting_outcome_at');
        $this->addSql('ALTER TABLE core_npc_schedule DROP COLUMN IF EXISTS meeting_outcome');
        $this->addSql('ALTER TABLE core_npc_schedule DROP COLUMN IF EXISTS meeting');
    }
}
