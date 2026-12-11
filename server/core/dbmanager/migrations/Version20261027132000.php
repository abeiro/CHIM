<?php

/**
 * Adds the release date to the server entity table.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261027132000 extends AbstractMigration
{
    /**
     * Adds a nullable release date to existing and future server records.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE server ADD release_date DATE DEFAULT NULL');
    }

    /**
     * Removes the release date column.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE server DROP release_date');
    }
}
