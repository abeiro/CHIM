<?php

/**
 * Keeps each worldspace's terrain LOD settings, as the game reports them, for the Background Life map registry.
 *
 * The game reads LODSettings\<EditorID>.lod: the south-west cell, the stride (cells per side) and the lowest and
 * highest LOD level. The location export now sends them with each worldspace; core_worldspace.lod holds them as
 * {"x0", "y0", "stride", "min_level", "max_level"}, or null when the worldspace has none or an older plugin sent
 * nothing. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261202210000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Keep worldspace terrain LOD settings';
    }

    /**
     * Adds the lod column.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_worldspace ADD COLUMN IF NOT EXISTS lod JSONB DEFAULT NULL');
    }

    /**
     * Removes the lod column.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_worldspace DROP COLUMN IF EXISTS lod');
    }
}
