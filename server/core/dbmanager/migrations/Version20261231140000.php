<?php

/** Music is selected globally. Provider credentials remain in the Launcher. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231140000 extends AbstractMigration
{
    public function getDescription(): string
    {
        return 'Store named music connectors for bard performances';
    }

    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_music_connector (
                id SERIAL PRIMARY KEY,
                label TEXT NOT NULL,
                driver TEXT NOT NULL,
                model TEXT NOT NULL,
                url TEXT NULL,
                duration INTEGER NULL,
                style TEXT NOT NULL,
                conversion TEXT NOT NULL DEFAULT 'off'
            )
            SQL);
    }

    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Removing music connectors would discard saved music settings.');
    }
}
