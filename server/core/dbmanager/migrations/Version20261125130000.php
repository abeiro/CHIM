<?php

/** Records when the last combat bark of each playthrough was admitted. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125130000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_combat_bark, the time of the last admitted combat bark of each playthrough';
    }

    /**
     * Adds one row per playthrough holding a single wall-clock time shared by every speaker.
     *
     * The row has no game time, actor or session, so loading an earlier save
     * never reopens a bark, and one NPC's bark silences every other NPC.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE core_combat_bark (
                playthrough_id UUID NOT NULL PRIMARY KEY REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE,
                admitted_at TIMESTAMP(6) WITH TIME ZONE NOT NULL
            )
            SQL);
    }

    /** Drops the combat bark times; the barks' requests and queue messages are untouched. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_combat_bark');
    }
}
