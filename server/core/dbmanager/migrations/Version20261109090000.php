<?php

/**
 * Adds the location catalog: worldspaces, locations, their markers and their per-playthrough state.
 *
 * core_location holds game locations (one per plugin + local FormID, by a
 * partial unique index), curated sub-areas and player places; only game rows
 * have a FormID of their own. core_location_marker keeps each marker reference
 * as the game reported it, so the global position can be computed again.
 * core_worldspace records which map each worldspace's coordinates belong to.
 * core_location_state keeps the save-dependent cleared flag per playthrough.
 * No row refers to a runtime FormID; last_seen_rid is kept for tracing only.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261109090000 extends AbstractMigration
{
    // A plugin key as core_plugins stores it, and a local FormID with the load-order part zero.
    private const FORM_KEY = "CHECK (%1\$s IS NULL OR (%1\$s <> '' AND %1\$s = lower(btrim(%1\$s)))), CHECK (%2\$s IS NULL OR %2\$s ~ '^00[0-9A-F]{6}$'), ";

    /**
     * Creates the four catalog tables and their indexes.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_worldspace ('
            . 'worldspace_id BIGSERIAL PRIMARY KEY, plugin VARCHAR(255) NOT NULL, baseid VARCHAR(8) NOT NULL, '
            . 'editor_id TEXT DEFAULT NULL, name TEXT DEFAULT NULL, '
            . 'parent_plugin VARCHAR(255) DEFAULT NULL, parent_baseid VARCHAR(8) DEFAULT NULL, '
            . 'uses_parent_map BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'map_worldspace_id BIGINT DEFAULT NULL REFERENCES public.core_worldspace (worldspace_id) ON DELETE SET NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . sprintf(self::FORM_KEY, 'plugin', 'baseid')
            . sprintf(self::FORM_KEY, 'parent_plugin', 'parent_baseid')
            . 'CONSTRAINT core_worldspace_form_idx UNIQUE (plugin, baseid))'
        );

        $this->addSql(
            'CREATE TABLE public.core_location ('
            . 'location_id BIGSERIAL PRIMARY KEY, '
            . "kind VARCHAR(16) NOT NULL CHECK (kind IN ('game', 'curated', 'player')), "
            . 'plugin VARCHAR(255) DEFAULT NULL, baseid VARCHAR(8) DEFAULT NULL, '
            . 'name TEXT NOT NULL, editor_id TEXT DEFAULT NULL, '
            . 'parent_location_id BIGINT DEFAULT NULL REFERENCES public.core_location (location_id) ON DELETE SET NULL, '
            . 'parent_plugin VARCHAR(255) DEFAULT NULL, parent_baseid VARCHAR(8) DEFAULT NULL, '
            . 'hold_location_id BIGINT DEFAULT NULL REFERENCES public.core_location (location_id) ON DELETE SET NULL, '
            . "keywords JSONB NOT NULL DEFAULT '[]', tags JSONB NOT NULL DEFAULT '[]', "
            . 'anchor_plugin VARCHAR(255) DEFAULT NULL, anchor_baseid VARCHAR(8) DEFAULT NULL, '
            . 'map_worldspace_id BIGINT DEFAULT NULL REFERENCES public.core_worldspace (worldspace_id) ON DELETE SET NULL, '
            . 'map_x DOUBLE PRECISION DEFAULT NULL, map_y DOUBLE PRECISION DEFAULT NULL, '
            . "position_source VARCHAR(32) NOT NULL DEFAULT 'none', radius DOUBLE PRECISION DEFAULT NULL, "
            . 'source VARCHAR(32) NOT NULL, playthrough_id UUID DEFAULT NULL, last_seen_rid VARCHAR(8) DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . sprintf(self::FORM_KEY, 'plugin', 'baseid')
            . sprintf(self::FORM_KEY, 'parent_plugin', 'parent_baseid')
            . sprintf(self::FORM_KEY, 'anchor_plugin', 'anchor_baseid')
            . "CHECK ((kind = 'game') = (plugin IS NOT NULL AND baseid IS NOT NULL)), "
            . "CHECK (kind <> 'player' OR playthrough_id IS NOT NULL))"
        );
        $this->addSql("CREATE UNIQUE INDEX core_location_game_form_idx ON public.core_location (plugin, baseid) WHERE kind = 'game'");
        $this->addSql('CREATE INDEX core_location_parent_idx ON public.core_location (parent_location_id)');
        $this->addSql('CREATE INDEX core_location_parent_form_idx ON public.core_location (parent_plugin, parent_baseid)');

        $this->addSql(
            'CREATE TABLE public.core_location_marker ('
            . 'id BIGSERIAL PRIMARY KEY, '
            . 'location_id BIGINT NOT NULL REFERENCES public.core_location (location_id) ON DELETE CASCADE, '
            . "marker_type VARCHAR(32) NOT NULL CHECK (marker_type IN ('location_center', 'inside_entrance', 'boss_treasure', "
            . "'outside_entrance', 'map_marker', 'world_marker', 'horse_marker')), "
            . 'plugin VARCHAR(255) NOT NULL, baseid VARCHAR(8) NOT NULL, '
            . 'cell_plugin VARCHAR(255) DEFAULT NULL, cell_baseid VARCHAR(8) DEFAULT NULL, interior BOOLEAN DEFAULT NULL, '
            . 'worldspace_id BIGINT DEFAULT NULL REFERENCES public.core_worldspace (worldspace_id) ON DELETE SET NULL, '
            . 'x DOUBLE PRECISION DEFAULT NULL, y DOUBLE PRECISION DEFAULT NULL, z DOUBLE PRECISION DEFAULT NULL, '
            . 'disabled BOOLEAN NOT NULL DEFAULT FALSE, '
            . sprintf(self::FORM_KEY, 'plugin', 'baseid')
            . sprintf(self::FORM_KEY, 'cell_plugin', 'cell_baseid')
            . 'CONSTRAINT core_location_marker_ref_idx UNIQUE (location_id, marker_type, plugin, baseid))'
        );

        $this->addSql(
            'CREATE TABLE public.core_location_state ('
            . 'playthrough_id UUID NOT NULL, '
            . 'location_id BIGINT NOT NULL REFERENCES public.core_location (location_id) ON DELETE CASCADE, '
            . 'cleared BOOLEAN NOT NULL, updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (playthrough_id, location_id))'
        );
    }

    /**
     * Drops the catalog tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_location_state');
        $this->addSql('DROP TABLE public.core_location_marker');
        $this->addSql('DROP TABLE public.core_location');
        $this->addSql('DROP TABLE public.core_worldspace');
    }
}
