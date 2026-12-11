<?php

/**
 * Creates core_npc_perception: what each NPC last saw from its own eyes, as the game scanned it.
 *
 * One row per NPC and playthrough holds the newest point-of-view scan: the people and objects in the NPC's line of
 * sight, tagged by name, kind, distance, direction and state. Prompts read it for that NPC only; a newer scan
 * replaces it. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261204143500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_npc_perception for NPC point-of-view scans';
    }

    /**
     * Creates the table.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS public.core_npc_perception ('
            . 'playthrough_id VARCHAR(36) NOT NULL, character_id INTEGER NOT NULL, '
            . 'session_id VARCHAR(64) NOT NULL, gamets BIGINT NOT NULL, cell TEXT NULL, '
            . "tags JSONB NOT NULL DEFAULT '[]'::jsonb, "
            . 'scanned_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (playthrough_id, character_id))');
    }

    /**
     * Drops the table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_npc_perception');
    }
}
