<?php

/**
 * Adds what the game's Send All Factions export needs: core_faction.editor_id and the faction export record.
 *
 * editor_id stays NULL until an export sends one; NPC registration never
 * writes it. core_faction_catalog_state has a single row (id 1), absent until
 * the first export that reached its final batch: when it finished, which
 * export it was, how many factions were stored then and a fingerprint of the
 * plugins that were loaded. The game compares that fingerprint with the
 * current manifest to decide whether to export again, as it does for
 * locations. No existing row changes. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261219090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_faction.editor_id and core_faction_catalog_state';
    }

    /**
     * Adds the nullable column and the single-row export record. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_faction ADD COLUMN IF NOT EXISTS editor_id VARCHAR(255) DEFAULT NULL');
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_faction_catalog_state ('
            . 'id SMALLINT NOT NULL PRIMARY KEY CONSTRAINT core_faction_catalog_state_single CHECK (id = 1), '
            . 'export_id TEXT DEFAULT NULL, load_order_fingerprint VARCHAR(64) DEFAULT NULL, '
            . 'game_factions INTEGER NOT NULL DEFAULT 0, last_full_export_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)'
        );
    }

    /**
     * Drops the export record and the column; the next load asks the game for a full export again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_faction_catalog_state');
        $this->addSql('ALTER TABLE core_faction DROP COLUMN IF EXISTS editor_id');
    }
}
