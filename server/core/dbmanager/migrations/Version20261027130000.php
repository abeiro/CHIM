<?php

/**
 * Creates the initial server entity table.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261027130000 extends AbstractMigration
{
    /**
     * Creates the table required by the Server entity.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE server ('
            . 'id SERIAL NOT NULL, '
            . 'version VARCHAR(255) NOT NULL, '
            . 'release_name VARCHAR(255) NOT NULL, '
            . 'last_client_connected TIMESTAMP(0) WITHOUT TIME ZONE DEFAULT NULL, '
            . 'PRIMARY KEY(id)'
            . ')'
        );
    }

    /**
     * Removes the server table created by this migration.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE server');
    }
}
