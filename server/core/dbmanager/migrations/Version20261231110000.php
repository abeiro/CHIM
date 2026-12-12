<?php

/** Install the shared filler library once, preserving later user choices across upgrades. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231110000 extends AbstractMigration {
    /** Describe this change in the migration list. */
    public function getDescription(): string {
        return 'Add a global TTS Studio filler library with twelve built-in lines';
    }

    /** The client accepts short UTF-8 text, bounded in bytes. Only this migration marks lines as shipped. */
    public function up(Schema $schema): void {
        $this->addSql(<<<'SQL'
            CREATE TABLE core_tts_filler (
                id INTEGER GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
                line TEXT NOT NULL CHECK (octet_length(line) BETWEEN 1 AND 64 AND line = btrim(line)),
                shipped BOOLEAN NOT NULL DEFAULT FALSE,
                enabled BOOLEAN NOT NULL DEFAULT TRUE,
                revision INTEGER NOT NULL DEFAULT 1
            )
            SQL);
        $this->addSql('CREATE UNIQUE INDEX core_tts_filler_line ON core_tts_filler (lower(line))');
        $this->addSql(<<<'SQL'
            INSERT INTO core_tts_filler (line, shipped) VALUES
                ('Hmm...', TRUE), ('Uh...', TRUE), ('Well...', TRUE),
                ('Let me think...', TRUE), ('One moment...', TRUE), ('Let''s see...', TRUE),
                ('Ah...', TRUE), ('Er...', TRUE), ('Now then...', TRUE),
                ('Give me a moment...', TRUE), ('How shall I put this...', TRUE), ('Let me see...', TRUE)
            SQL);
    }

    /** Reverting this feature removes its custom entries as well. */
    public function down(Schema $schema): void {
        $this->addSql('DROP TABLE core_tts_filler');
    }
}
