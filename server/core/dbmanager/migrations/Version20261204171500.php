<?php

/**
 * Adds the NPC's own-eyes picture description and its noticed-sightings memory to core_npc_perception, and lets the
 * Soulgaze gallery keep those pictures (source 'perception').
 *
 * pov_text is what the NPC's vision connector described in a frame taken from (or near) the NPC's point of view,
 * pov_gamets and pov_described_at when, and pov_image_id the gallery picture when frames are kept. noticed maps a
 * sighting key to the game time it was last written to the NPC's history, so the same sighting is noted once a day.
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261204171500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add point-of-view picture text and noticed sightings to core_npc_perception';
    }

    /**
     * Adds the columns and widens the gallery source check.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_npc_perception ADD COLUMN IF NOT EXISTS pov_text TEXT NULL');
        $this->addSql('ALTER TABLE public.core_npc_perception ADD COLUMN IF NOT EXISTS pov_gamets BIGINT NULL');
        $this->addSql('ALTER TABLE public.core_npc_perception ADD COLUMN IF NOT EXISTS pov_described_at TIMESTAMP(6) WITH TIME ZONE NULL');
        $this->addSql('ALTER TABLE public.core_npc_perception ADD COLUMN IF NOT EXISTS pov_image_id VARCHAR(36) NULL');
        $this->addSql("ALTER TABLE public.core_npc_perception ADD COLUMN IF NOT EXISTS noticed JSONB NOT NULL DEFAULT '{}'::jsonb");
        $this->addSql('ALTER TABLE public.core_soulgaze_image DROP CONSTRAINT IF EXISTS core_soulgaze_image_source_check');
        $this->addSql('ALTER TABLE public.core_soulgaze_image ADD CONSTRAINT core_soulgaze_image_source_check '
            . "CHECK (source IN ('scene', 'capture', 'portrait', 'action', 'upload', 'reimagine', 'animate', 'perception'))");
    }

    /**
     * Drops the columns and restores the source check (removing any 'perception' gallery rows first).
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM public.core_soulgaze_image WHERE source = 'perception'");
        $this->addSql('ALTER TABLE public.core_soulgaze_image DROP CONSTRAINT IF EXISTS core_soulgaze_image_source_check');
        $this->addSql('ALTER TABLE public.core_soulgaze_image ADD CONSTRAINT core_soulgaze_image_source_check '
            . "CHECK (source IN ('scene', 'capture', 'portrait', 'action', 'upload', 'reimagine', 'animate'))");
        foreach (['noticed', 'pov_image_id', 'pov_described_at', 'pov_gamets', 'pov_text'] as $column) {
            $this->addSql("ALTER TABLE public.core_npc_perception DROP COLUMN IF EXISTS {$column}");
        }
    }
}
