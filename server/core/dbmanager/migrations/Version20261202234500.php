<?php

/**
 * Lets core_oghma_catalog_state record supplement packages beside the primary catalog.
 *
 * The single state row keeps describing the primary (donor) catalog in its own columns and stays the Oghma write
 * lock. supplements holds one entry per imported supplement package, keyed by its name (for example "npcs"):
 * catalog_version, articles_sha256, manifest_sha256, row_count and imported_at. Existing rows get an empty object.
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261202234500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Record Oghma supplement packages in the catalog state';
    }

    /**
     * Adds the supplements column with an empty object for the existing row.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_oghma_catalog_state ADD COLUMN IF NOT EXISTS supplements JSONB NOT NULL DEFAULT '{}'::jsonb");
    }

    /**
     * Drops the supplements column; supplement articles and bindings stay stored.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_oghma_catalog_state DROP COLUMN IF EXISTS supplements');
    }
}
