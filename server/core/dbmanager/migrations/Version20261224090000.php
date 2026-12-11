<?php

/**
 * Adds core_scene_note, the one standing scene note of a playthrough that every answering NPC reads until it is cleared.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261224090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_scene_note for the standing scene note of a playthrough';
    }

    /**
     * Creates the note table; running it again changes nothing.
     *
     * A playthrough has at most one row. It is kept across saves and loads until the player clears it, and
     * deleting the playthrough deletes it.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_scene_note ('
            . 'playthrough_id UUID NOT NULL, '
            . 'text TEXT NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (playthrough_id), '
            . 'CONSTRAINT core_scene_note_text CHECK (OCTET_LENGTH(text) BETWEEN 1 AND 500), '
            . 'CONSTRAINT core_scene_note_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
    }

    /**
     * Drops the note table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_scene_note');
    }
}
