<?php

/**
 * Lets a narrator generation claim remember its load, its age and a cancellation.
 *
 * core_narrator_generation keeps one row per operation whose single provider attempt is reserved. The new
 * session_id is the load that took the claim, so a cancel from another load is refused; cancelled marks an
 * operation the game gave up, so its line is never committed and the row is not released; claimed_at lets old
 * claims that were kept to refuse a retry be pruned. Existing rows keep no load, are not cancelled, and count
 * as claimed now. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261202130000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the load, age and cancellation of narrator generation claims';
    }

    /**
     * Adds the three columns when they are missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_narrator_generation '
            . 'ADD COLUMN IF NOT EXISTS session_id UUID DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS cancelled BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'ADD COLUMN IF NOT EXISTS claimed_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP'
        );
    }

    /**
     * Drops the three columns.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_narrator_generation DROP COLUMN IF EXISTS claimed_at, '
            . 'DROP COLUMN IF EXISTS cancelled, DROP COLUMN IF EXISTS session_id'
        );
    }
}
