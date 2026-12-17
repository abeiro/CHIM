<?php

/**
 * Moves the item text CHIM generates out of the catalog table into core_item_description_custom.
 *
 * core_item_description keeps only what the server ships (the catalog). The
 * game's own item text and picture descriptions (ItemVision) were stored there
 * under catalog_version chim-game-text and chim-picture; they become custom rows
 * with origin game and picture, which the origin check now allows. A key that
 * already has a custom row keeps it (an author's row wins) and its generated
 * row is dropped. created_at and updated_at move as they are, so an unfinished
 * picture claim still works and the hourly limits still count it. Running it
 * again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270131090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Move generated item descriptions (game text, pictures) into the custom item description table';
    }

    /**
     * Widens the origin check, copies the generated rows across and removes them from the catalog table.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_item_description_custom DROP CONSTRAINT IF EXISTS core_item_description_custom_origin_check, '
            . "ADD CONSTRAINT core_item_description_custom_origin_check CHECK (origin IN ('manual', 'import', 'game', 'picture'))"
        );
        $this->addSql(
            'INSERT INTO core_item_description_custom (plugin, baseid, name, description, origin, created_at, updated_at) '
            . "SELECT plugin, baseid, name, description, CASE catalog_version WHEN 'chim-game-text' THEN 'game' ELSE 'picture' END, "
            . 'created_at, updated_at FROM core_item_description '
            . "WHERE catalog_version IN ('chim-game-text', 'chim-picture') ON CONFLICT (plugin, baseid) DO NOTHING"
        );
        $this->addSql("DELETE FROM core_item_description WHERE catalog_version IN ('chim-game-text', 'chim-picture')");
    }

    /**
     * Moves the generated rows back into the catalog table and restores the narrower origin check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'INSERT INTO core_item_description (plugin, baseid, reported_plugin, name, description, catalog_version, row_sha256, created_at, updated_at) '
            . "SELECT plugin, baseid, plugin, COALESCE(name, ''), COALESCE(description, ''), "
            . "CASE origin WHEN 'game' THEN 'chim-game-text' ELSE 'chim-picture' END, "
            . "encode(sha256(convert_to(COALESCE(description, ''), 'UTF8')), 'hex'), created_at, updated_at "
            . "FROM core_item_description_custom WHERE origin IN ('game', 'picture') ON CONFLICT (plugin, baseid) DO NOTHING"
        );
        $this->addSql("DELETE FROM core_item_description_custom WHERE origin IN ('game', 'picture')");
        $this->addSql(
            'ALTER TABLE core_item_description_custom DROP CONSTRAINT IF EXISTS core_item_description_custom_origin_check, '
            . "ADD CONSTRAINT core_item_description_custom_origin_check CHECK (origin IN ('manual', 'import'))"
        );
    }
}
