<?php

/**
 * Asks the game for one full location export. Exports before map icons were sent stored city markers without
 * their icon (Riften, Solitude), and the plugin now also sends a city's own map marker found by name (Whiterun).
 * Clearing last_full_export_at makes sync-status answer never_exported once; the next complete export sets it
 * again. Locations and markers are kept; an empty catalog state is left as it is.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270126090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Ask for one full location export so city map icons are stored';
    }

    /**
     * Clears the time of the last full export.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('UPDATE core_location_catalog_state SET last_full_export_at = NULL');
    }

    /**
     * Nothing to restore: the next full export records its own time.
     */
    public function down(Schema $schema): void
    {
    }
}
