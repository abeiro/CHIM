<?php

/**
 * Adds core_location_visited: the game locations the player has been to in each playthrough, as the game reports
 * them (POST /api/v1/locations/visited). The Background Life map shows only these, and the places inside them,
 * unless bgl.map_reveal_all is on. Rows go with their playthrough (PlaythroughDeleteDAO) or location. Running this
 * again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270127090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the locations visited in each playthrough';
    }

    /**
     * Creates the table. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_location_visited ('
            . 'playthrough_id UUID NOT NULL, '
            . 'location_id BIGINT NOT NULL REFERENCES public.core_location (location_id) ON DELETE CASCADE, '
            . 'PRIMARY KEY (playthrough_id, location_id))'
        );
    }

    /**
     * Drops the table; the visited places are lost.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_location_visited');
    }
}
