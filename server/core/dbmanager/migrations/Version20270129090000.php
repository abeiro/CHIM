<?php

/**
 * Points the ACE-Step music preset at DwemerDistro's ACE-Step component (port 8026). Only a preset still on the old
 * default origin, http://127.0.0.1:8001, changes; an origin the user edited is kept. Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270129090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Point the ACE-Step music preset at the DwemerDistro port';
    }

    /**
     * Moves the untouched default origin to the new port.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "UPDATE public.core_music_connector SET url = 'http://127.0.0.1:8026' "
            . "WHERE driver = 'ace' AND url = 'http://127.0.0.1:8001'"
        );
    }

    /**
     * Leaves the origin in place: it may be the user's saved setting by now.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('The ACE-Step origin may hold the user\'s saved setting.');
    }
}
