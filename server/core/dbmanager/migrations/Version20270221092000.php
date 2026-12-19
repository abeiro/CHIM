<?php

/**
 * Runs Version20270221090000 (hidden Global profile ID and legacy fallback record) where it was skipped.
 *
 * In the abeiro fork another migration, now Version20270221091000, was published under the number 20270221090000.
 * A database that ran that one lists the number as done, so Doctrine never runs the profile migration there, and the
 * later code and migrations need its record. This runs the same steps. They change nothing once the record exists,
 * so every other database is left as it is.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;

require_once __DIR__ . '/Version20270221090000.php';

final class Version20270221092000 extends Version20270221090000
{
    /** Describes the migration in the status list. */
    public function getDescription(): string
    {
        return 'Give the hidden Global profile ID 1 where its migration number was already used';
    }

    /** Undoes nothing: undoing Version20270221090000 moves the rows back. */
    public function down(Schema $schema): void
    {
        $this->write('Undone by Version20270221090000.');
    }
}
