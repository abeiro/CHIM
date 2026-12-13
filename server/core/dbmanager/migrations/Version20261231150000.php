<?php

/** Keep the recording and its performance details together across audio cache clears. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231150000 extends AbstractMigration {
    /** Identify this migration in the server updater. */
    public function getDescription(): string {
        return 'Store bard songs and favourites with their playthrough';
    }

    /** Retain the original performer and voice even when connector settings change. */
    public function up(Schema $schema): void {
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_bard_song (
                id SERIAL PRIMARY KEY,
                playthrough_id UUID NOT NULL REFERENCES core_playthrough(playthrough_id) ON DELETE CASCADE,
                character_id INTEGER NOT NULL,
                performer TEXT NOT NULL,
                title TEXT NOT NULL,
                lyrics TEXT NOT NULL,
                location TEXT NOT NULL,
                provider TEXT NOT NULL,
                model TEXT NOT NULL,
                voice TEXT NOT NULL,
                recording_key TEXT NOT NULL UNIQUE,
                repertoire TEXT NOT NULL,
                duration_ms INTEGER NOT NULL,
                favourite BOOLEAN NOT NULL DEFAULT FALSE,
                created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
                last_requested_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
                audio BYTEA NOT NULL CHECK (octet_length(audio) BETWEEN 144000 AND 9000000)
            )
            SQL);
        $this->addSql('CREATE INDEX IF NOT EXISTS bard_repertoire ON core_bard_song (repertoire, last_requested_at DESC)');
        $this->addSql('CREATE INDEX IF NOT EXISTS bard_playthrough ON core_bard_song (playthrough_id, id DESC)');
    }

    /** A downgrade must not destroy a player's recordings. */
    public function down(Schema $schema): void {
        $this->throwIrreversibleMigrationException('Removing the song library would delete recordings.');
    }
}
