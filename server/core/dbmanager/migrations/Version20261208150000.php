<?php

/**
 * Adds what a save shows in the UI to core_playthrough: the character the game reported and the player's save name.
 *
 * character_name, character_race, character_level, last_location and last_save_file are written only by the
 * save/load signal (the optional "player" object). last_played_at is set on every accepted save or load. save_name
 * is written only by the rename route; it is the player's name for the save and holds at most 80 characters.
 * Existing rows keep their data: the text columns start empty, the others null. Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261208150000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add character, last played and save name columns to core_playthrough';
    }

    /**
     * Adds the seven columns and the save name length check. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_playthrough ADD COLUMN IF NOT EXISTS character_name TEXT DEFAULT '' NOT NULL");
        $this->addSql("ALTER TABLE core_playthrough ADD COLUMN IF NOT EXISTS character_race TEXT DEFAULT '' NOT NULL");
        $this->addSql('ALTER TABLE core_playthrough ADD COLUMN IF NOT EXISTS character_level INT DEFAULT NULL');
        $this->addSql("ALTER TABLE core_playthrough ADD COLUMN IF NOT EXISTS last_location TEXT DEFAULT '' NOT NULL");
        $this->addSql("ALTER TABLE core_playthrough ADD COLUMN IF NOT EXISTS last_save_file TEXT DEFAULT '' NOT NULL");
        $this->addSql('ALTER TABLE core_playthrough ADD COLUMN IF NOT EXISTS last_played_at TIMESTAMP(0) WITH TIME ZONE DEFAULT NULL');
        $this->addSql('ALTER TABLE core_playthrough ADD COLUMN IF NOT EXISTS save_name TEXT DEFAULT NULL');
        $this->addSql('ALTER TABLE core_playthrough DROP CONSTRAINT IF EXISTS core_playthrough_save_name_length');
        $this->addSql(
            'ALTER TABLE core_playthrough ADD CONSTRAINT core_playthrough_save_name_length '
            . 'CHECK (save_name IS NULL OR char_length(save_name) BETWEEN 1 AND 80)'
        );
    }

    /**
     * Removes the seven columns; the reported character data and save names are lost.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_playthrough DROP CONSTRAINT IF EXISTS core_playthrough_save_name_length');
        foreach (['save_name', 'last_played_at', 'last_save_file', 'last_location', 'character_level', 'character_race', 'character_name'] as $column) {
            $this->addSql('ALTER TABLE core_playthrough DROP COLUMN IF EXISTS ' . $column);
        }
    }
}
