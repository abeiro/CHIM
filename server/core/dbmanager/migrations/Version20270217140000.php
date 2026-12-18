<?php

/**
 * Lets two NPCs keep a meetup: two linked one-time Stays with meeting 'npc'.
 *
 * core_npc_schedule gains meet_partner_id (the other NPC) and meet_link (a UUID both rows share). Both are nullable,
 * so the routine snapshots of older save marks still restore through jsonb_populate_record. The check ties them to
 * meeting 'npc' and is written with IS NOT DISTINCT FROM and explicit NULL tests, so no part of it can pass by
 * evaluating to NULL. A partial index finds the other row of a pair. core_npc_schedule_occurrence gains reach_refused_at
 * (when a run ended after the game refused to move the distant NPC there because the player was near the place), so a
 * meetup decided later does not blame that NPC. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270217140000 extends AbstractMigration
{
    /** Names the change in server status. */
    public function getDescription(): string
    {
        return 'Let two NPC schedules be the linked halves of a meetup between NPCs';
    }

    /** Adds the link columns and the refusal column, then the check and the index only when they are missing. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_schedule_occurrence ADD COLUMN IF NOT EXISTS reach_refused_at BIGINT NULL');
        $this->addSql('ALTER TABLE core_npc_schedule ADD COLUMN IF NOT EXISTS meet_partner_id INTEGER NULL');
        $this->addSql('ALTER TABLE core_npc_schedule ADD COLUMN IF NOT EXISTS meet_link UUID NULL');
        $this->addSql(<<<'SQL'
            DO $$
            BEGIN
                IF NOT EXISTS (SELECT 1 FROM pg_constraint
                    WHERE conrelid = 'core_npc_schedule'::regclass AND conname = 'core_npc_schedule_meet_link_check') THEN
                    ALTER TABLE core_npc_schedule ADD CONSTRAINT core_npc_schedule_meet_link_check CHECK (
                        (meet_link IS NULL AND meet_partner_id IS NULL AND meeting IS DISTINCT FROM 'npc')
                        OR (meet_link IS NOT NULL AND meet_partner_id IS NOT NULL AND meeting IS NOT DISTINCT FROM 'npc'
                            AND meet_partner_id <> character_id));
                END IF;
            END $$;
            SQL);
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_schedule_meet_link_idx ON core_npc_schedule (playthrough_id, meet_link) '
            . 'WHERE meet_link IS NOT NULL');
    }

    /** Drops the index, the check and the columns; meetup rows become plain one-time stays that keep meeting 'npc'. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_npc_schedule_meet_link_idx');
        $this->addSql('ALTER TABLE core_npc_schedule DROP CONSTRAINT IF EXISTS core_npc_schedule_meet_link_check');
        $this->addSql('ALTER TABLE core_npc_schedule DROP COLUMN IF EXISTS meet_link');
        $this->addSql('ALTER TABLE core_npc_schedule DROP COLUMN IF EXISTS meet_partner_id');
        $this->addSql('ALTER TABLE core_npc_schedule_occurrence DROP COLUMN IF EXISTS reach_refused_at');
    }
}
