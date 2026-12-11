<?php

/**
 * Creates core_vision_description: the stored look of each NPC and location, described from game frames or authored.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261120150000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_vision_description for stored NPC and location looks';
    }

    /**
     * Creates the table and the index the hourly limit counts with; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS public.core_vision_description ('
            . "subject_kind VARCHAR(16) NOT NULL CHECK (subject_kind IN ('npc', 'location')), "
            . 'subject_id BIGINT NOT NULL, '
            . "playthrough_id VARCHAR(36) NOT NULL DEFAULT '', "
            . 'description TEXT NULL, authored TEXT NULL, locked BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'gamets BIGINT NULL, '
            . 'described_at TIMESTAMP(6) WITH TIME ZONE NULL, attempted_at TIMESTAMP(6) WITH TIME ZONE NULL, '
            . 'session_id VARCHAR(64) NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (subject_kind, subject_id, playthrough_id))');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_vision_description_attempt_idx ON public.core_vision_description (attempted_at)');
    }

    /**
     * Drops the table with every stored and authored look.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_vision_description');
    }
}
