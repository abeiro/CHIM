<?php

/** Keep narrator diaries, their opt-in and the game's confirmed author separate from NPCs. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version00000000000008 extends AbstractMigration
{
    /** Existing and new narrators start without permission to write. */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_narrator_diary_target (
                playthrough_id uuid PRIMARY KEY REFERENCES core_playthrough ON DELETE CASCADE,
                session_id uuid NOT NULL,
                token uuid NOT NULL,
                confirmed boolean NOT NULL
            )
            SQL);
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_narrator_diary_setting (
                playthrough_id uuid REFERENCES core_playthrough ON DELETE CASCADE,
                narrator_id uuid NOT NULL,
                enabled boolean NOT NULL DEFAULT FALSE,
                revision integer NOT NULL DEFAULT 1,
                PRIMARY KEY (playthrough_id, narrator_id)
            )
            SQL);
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_narrator_diary (
                id bigserial PRIMARY KEY,
                playthrough_id uuid NOT NULL REFERENCES core_playthrough ON DELETE CASCADE,
                narrator_id uuid NOT NULL,
                definition_id uuid NOT NULL,
                author_name text NOT NULL,
                last_event_id bigint NOT NULL REFERENCES core_context_event ON DELETE CASCADE,
                gamets bigint NOT NULL,
                written_at timestamptz NOT NULL DEFAULT clock_timestamp(),
                body text NOT NULL CHECK (length(body) BETWEEN 1 AND 4000),
                UNIQUE (playthrough_id, narrator_id, last_event_id)
            )
            SQL);
        $this->addSql('CREATE INDEX IF NOT EXISTS narrator_diary_book ON core_narrator_diary (playthrough_id, narrator_id, id DESC)');
        $this->addSql('CREATE OR REPLACE TRIGGER core_timeline_archive AFTER DELETE ON core_narrator_diary
            REFERENCING OLD TABLE AS archived_rows FOR EACH STATEMENT EXECUTE FUNCTION core_timeline_archive_row()');
    }

    /** Preserve authored text when restoring an older installation. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException();
    }
}
