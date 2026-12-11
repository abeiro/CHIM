<?php

/**
 * Adds the latest server status check to the server table.
 *
 * The root page writes here each time it checks the server: whether it was
 * ready, when, the last database migration applied, and every check line,
 * extension states included, so the history of updates can be followed.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261103180000 extends AbstractMigration
{
    /**
     * Adds status, status_checked_at, schema_version and status_report to server.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.server '
            . 'ADD COLUMN status TEXT DEFAULT NULL, '
            . 'ADD COLUMN status_checked_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'ADD COLUMN schema_version TEXT DEFAULT NULL, '
            . "ADD COLUMN status_report JSONB NOT NULL DEFAULT '{}'"
        );
    }

    /**
     * Removes the four status columns.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.server '
            . 'DROP COLUMN status_report, '
            . 'DROP COLUMN schema_version, '
            . 'DROP COLUMN status_checked_at, '
            . 'DROP COLUMN status'
        );
    }
}
