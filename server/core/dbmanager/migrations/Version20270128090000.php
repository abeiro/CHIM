<?php

/**
 * Adds the navmesh graph the game uploads for Background Life travel times, and the routes found on it.
 *
 * core_bgl_nav_graph keeps one graph per signature: the navmeshes of one load
 * order as map nodes and walkable links (BglRoutes). core_bgl_nav_route caches
 * the route between two catalog locations on one graph, or that there is none.
 * Neither belongs to a playthrough: a graph describes the game's files, not a
 * save. Routes go with their graph or either location. Running this again
 * changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270128090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the navmesh graph and the routes of Background Life travel';
    }

    /**
     * Creates both tables. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_bgl_nav_graph ('
            . "signature VARCHAR(16) PRIMARY KEY CHECK (signature ~ '^[0-9a-f]{16}$'), "
            . "plugins JSONB NOT NULL DEFAULT '[]', "
            . "frames JSONB NOT NULL DEFAULT '[]', "
            . 'graph TEXT NOT NULL, '
            . 'node_count INTEGER NOT NULL, edge_count INTEGER NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, last_seen_at TIMESTAMP(6) WITH TIME ZONE NOT NULL)'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_bgl_nav_route ('
            . 'signature VARCHAR(16) NOT NULL REFERENCES public.core_bgl_nav_graph (signature) ON DELETE CASCADE, '
            . 'from_location_id BIGINT NOT NULL REFERENCES public.core_location (location_id) ON DELETE CASCADE, '
            . 'to_location_id BIGINT NOT NULL REFERENCES public.core_location (location_id) ON DELETE CASCADE, '
            . "ends JSONB NOT NULL DEFAULT '[]', "
            . 'length DOUBLE PRECISION DEFAULT NULL, points JSONB DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (signature, from_location_id, to_location_id))'
        );
    }

    /**
     * Drops both tables; the graphs and routes are lost until the game uploads its graph again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_bgl_nav_route');
        $this->addSql('DROP TABLE IF EXISTS public.core_bgl_nav_graph');
    }
}
