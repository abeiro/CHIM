<?php

/**
 * Adds core_location_marker.map_icon: the icon the game shows for a map marker (its MARKER_TYPE, such as 8 for a
 * Dwarven ruin), so the Locations page can show each location with its in-game map icon.
 *
 * The plugin sends it with each map marker on the next Send locations; until then it is null. Additive and guarded:
 * a fresh install and an upgrade end the same, and running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270115090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_location_marker.map_icon, the game map icon of a map marker';
    }

    /**
     * Adds the nullable icon column when missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_location_marker ADD COLUMN IF NOT EXISTS map_icon SMALLINT NULL');
    }

    /**
     * Drops the icon column; the next Send locations cannot fill it again until the migration runs.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_location_marker DROP COLUMN IF EXISTS map_icon');
    }
}
