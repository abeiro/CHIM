<?php

/**
 * Creates the core API badge table.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261027132500 extends AbstractMigration
{
    /**
     * Creates the API badge table and its unique label constraint.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_api_badge ('
            . 'id SERIAL NOT NULL, '
            . 'label TEXT NOT NULL, '
            . 'api_key TEXT NOT NULL, '
            . 'PRIMARY KEY(id), '
            . 'CONSTRAINT core_api_badge_label_unique UNIQUE (label)'
            . ')'
        );
    }

    /**
     * Removes the API badge table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_api_badge');
    }
}
