<?php

/**
 * Adds core_playthrough.character_voice_type: the player's voice type the game reports on save and load (the
 * player object's voice_type), the player's voice while Voice ID is blank. Existing rows start empty until the
 * next save or load. Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270125090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the character voice type to core_playthrough';
    }

    /**
     * Adds the column. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_playthrough ADD COLUMN IF NOT EXISTS character_voice_type TEXT DEFAULT '' NOT NULL");
    }

    /**
     * Removes the column; the reported voice types are lost.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_playthrough DROP COLUMN IF EXISTS character_voice_type');
    }
}
