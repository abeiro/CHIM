<?php

/**
 * Creates core_soulgaze_image, the Soulgaze gallery, and gives NPCs a portrait picked from it.
 *
 * Each row is one stored picture or video: a Soulgaze frame the player asked for (scene, place capture or NPC
 * portrait), an upload, or a Reimagine or Animate result. The file itself lives under cache/soulgaze-gallery,
 * named by image_id. core_npc.portrait_image_id names the gallery image an NPC card shows; deleting the image
 * clears it. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261203174500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_soulgaze_image and core_npc.portrait_image_id';
    }

    /**
     * Creates the table, its listing index and the portrait column.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS public.core_soulgaze_image ('
            . 'image_id VARCHAR(36) NOT NULL PRIMARY KEY, '
            . "source VARCHAR(16) NOT NULL CHECK (source IN ('scene', 'capture', 'portrait', 'action', 'upload', 'reimagine', 'animate')), "
            . "playthrough_id VARCHAR(36) NOT NULL DEFAULT '', "
            . "subject_kind VARCHAR(16) NULL CHECK (subject_kind IS NULL OR subject_kind IN ('npc', 'location')), "
            . 'subject_id BIGINT NULL, subject_name TEXT NULL, location_name TEXT NULL, gamets BIGINT NULL, '
            . "mime VARCHAR(32) NOT NULL CHECK (mime IN ('image/jpeg', 'image/png', 'image/webp', 'video/mp4')), "
            . 'bytes INTEGER NOT NULL, width INTEGER NULL, height INTEGER NULL, sha256 CHAR(64) NOT NULL, '
            . 'description TEXT NULL, prompt TEXT NULL, parent_image_id VARCHAR(36) NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_soulgaze_image_created_idx ON public.core_soulgaze_image (created_at)');
        $this->addSql('ALTER TABLE public.core_npc ADD COLUMN IF NOT EXISTS portrait_image_id VARCHAR(36) NULL');
    }

    /**
     * Drops the portrait column and the table. The files under cache/soulgaze-gallery stay.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_npc DROP COLUMN IF EXISTS portrait_image_id');
        $this->addSql('DROP TABLE IF EXISTS public.core_soulgaze_image');
    }
}
