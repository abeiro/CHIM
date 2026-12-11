<?php

/**
 * Lets a stored NPC look be marked out of date by a confirmed equipment change during one load.
 *
 * look_session_id is the load session that equipment_tm and frame_tm were
 * taken in; times of different loads are never compared. equipment_tm is the
 * game's time of the newest confirmed change of the NPC's worn equipment in
 * that load, and frame_tm the time the stored description's frame was taken
 * in it. Existing rows take null in all three, which is exactly how they
 * behaved before.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261122190000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the load session and equipment and frame times to core_vision_description';
    }

    /**
     * Adds the three nullable columns; safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_vision_description '
            . 'ADD COLUMN IF NOT EXISTS look_session_id VARCHAR(64) NULL, '
            . 'ADD COLUMN IF NOT EXISTS equipment_tm BIGINT NULL, '
            . 'ADD COLUMN IF NOT EXISTS frame_tm BIGINT NULL'
        );
    }

    /**
     * Drops the three columns; stored and authored looks stay.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_vision_description '
            . 'DROP COLUMN IF EXISTS look_session_id, DROP COLUMN IF EXISTS equipment_tm, DROP COLUMN IF EXISTS frame_tm'
        );
    }
}
