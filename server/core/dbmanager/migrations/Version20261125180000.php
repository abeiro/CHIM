<?php

/**
 * Adds core_director_scene_note, the short public scene notes the Director wrote for the current load (api/v1/dialogue/PLAN.md).
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125180000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_director_scene_note for Director scene notes';
    }

    /**
     * Creates the note table and its read index; running it again changes nothing.
     *
     * A row belongs to one playthrough and one load session and expires five
     * minutes of wall-clock time after it was written. The game's note UUID is
     * unique within its load, so a retried request finds its first row. A load
     * deletes every row, and deleting a playthrough deletes its rows.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_director_scene_note ('
            . 'id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'note_id UUID NOT NULL, '
            . 'text TEXT NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'expires_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_director_scene_note_key UNIQUE (playthrough_id, session_id, note_id), '
            . 'CONSTRAINT core_director_scene_note_text CHECK (OCTET_LENGTH(text) BETWEEN 1 AND 500), '
            . 'CONSTRAINT core_director_scene_note_time CHECK (expires_at > created_at), '
            . 'CONSTRAINT core_director_scene_note_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_director_scene_note_read_idx '
            . 'ON core_director_scene_note (playthrough_id, session_id, expires_at)'
        );
    }

    /**
     * Drops the note table and its index.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_director_scene_note');
    }
}
