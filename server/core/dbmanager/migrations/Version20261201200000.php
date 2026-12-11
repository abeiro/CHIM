<?php

/**
 * Adds the location overrides and the record of the last complete location export.
 *
 * core_location_custom holds what the configuration page writes over a
 * location, by location_id: a name, a description, type tags and whether the
 * location is hidden from prompts. A game location's own row is only ever
 * written by the export, so these values survive every re-export; a custom
 * location (curated or player) keeps its description here as well. A NULL
 * name or tags means "use the location's own".
 *
 * core_location_catalog_state has a single row (id 1): when the last complete
 * export from the game finished, which export it was, how many game locations
 * the catalog had then, and a fingerprint of the plugins that were loaded. The
 * game compares that fingerprint with the current manifest to decide whether
 * to export again. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261201200000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add location overrides and the location export record';
    }

    /**
     * Creates both tables when they are missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_location_custom ('
            . 'location_id BIGINT NOT NULL PRIMARY KEY REFERENCES public.core_location (location_id) ON DELETE CASCADE, '
            . 'name TEXT DEFAULT NULL, description TEXT DEFAULT NULL, tags JSONB DEFAULT NULL, '
            . 'hidden BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_location_catalog_state ('
            . 'id SMALLINT NOT NULL PRIMARY KEY CONSTRAINT core_location_catalog_state_single CHECK (id = 1), '
            . 'export_id TEXT DEFAULT NULL, load_order_fingerprint VARCHAR(64) DEFAULT NULL, '
            . 'game_locations INTEGER NOT NULL DEFAULT 0, last_full_export_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)'
        );
    }

    /**
     * Drops both tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_location_catalog_state');
        $this->addSql('DROP TABLE IF EXISTS public.core_location_custom');
    }
}
