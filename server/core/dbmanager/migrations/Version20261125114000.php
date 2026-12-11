<?php

/** Records the last admitted narrator welcome of each playthrough. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125114000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_narrator_welcome, the last admitted narrator welcome of each playthrough';
    }

    /**
     * Adds one row per playthrough: the load it welcomed and when, by database time.
     *
     * The row has no game time, so loading an earlier save never brings a welcome back.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE core_narrator_welcome (
                playthrough_id UUID NOT NULL PRIMARY KEY REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE,
                session_id UUID NOT NULL,
                admitted_at TIMESTAMP(6) WITH TIME ZONE NOT NULL
            )
            SQL);
    }

    /** Drops the welcome records; narrator checkpoints are untouched. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_narrator_welcome');
    }
}
