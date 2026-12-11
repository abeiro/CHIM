<?php

/**
 * Lets a location keep its outside doors: core_location_marker accepts the marker type outside_door.
 *
 * The game sends, for a location, the load doors outside (in a worldspace) that lead into one of its interiors,
 * so a house or shop that has markers only inside gets a position where its door stands. The type list of the
 * marker_type check gains outside_door; nothing else changes. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261202200000 extends AbstractMigration
{
    private const TYPES = "'location_center', 'inside_entrance', 'boss_treasure', 'outside_entrance', 'map_marker', 'world_marker', 'horse_marker'";

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Accept outside_door location markers';
    }

    /**
     * Replaces the marker type check with one that also accepts outside_door.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_location_marker DROP CONSTRAINT IF EXISTS core_location_marker_marker_type_check');
        $this->addSql('ALTER TABLE public.core_location_marker ADD CONSTRAINT core_location_marker_marker_type_check '
            . 'CHECK (marker_type IN (' . self::TYPES . ", 'outside_door'))");
    }

    /**
     * Removes the outside doors and restores the earlier type check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM public.core_location_marker WHERE marker_type = 'outside_door'");
        $this->addSql('ALTER TABLE public.core_location_marker DROP CONSTRAINT IF EXISTS core_location_marker_marker_type_check');
        $this->addSql('ALTER TABLE public.core_location_marker ADD CONSTRAINT core_location_marker_marker_type_check '
            . 'CHECK (marker_type IN (' . self::TYPES . '))');
    }
}
