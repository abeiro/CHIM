<?php

/**
 * Lets the shipped item catalog carry tags, such as "alcohol" on drinks, beside its name and description.
 *
 * Existing rows get no tags until the bundled catalog is imported again. Running this again changes nothing.
 * Rollback drops the column; the next import of the catalog writes the tags again.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270304090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add tags to the shipped item catalog';
    }

    /**
     * Adds the tags column, empty for every existing row.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_item_description ADD COLUMN IF NOT EXISTS tags TEXT NOT NULL DEFAULT ''");
    }

    /**
     * Drops the tags column; only shipped data is lost and an import restores it.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_item_description DROP COLUMN IF EXISTS tags');
    }
}
