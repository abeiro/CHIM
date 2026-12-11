<?php

/** Stores narrator checkpoints independently of the NPC timeline. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261109024100 extends AbstractMigration
{
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE core_narrator_definition (
                playthrough_id UUID NOT NULL REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE,
                narrator_id UUID NOT NULL,
                definition_id UUID NOT NULL,
                settings JSONB NOT NULL,
                PRIMARY KEY (playthrough_id, narrator_id, definition_id)
            )
            SQL);
        $this->addSql(<<<'SQL'
            CREATE TABLE core_narrator_transcript (
                playthrough_id UUID NOT NULL REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE,
                narrator_id UUID NOT NULL,
                entry_id UUID NOT NULL,
                parent_id UUID,
                role TEXT NOT NULL CHECK (role IN ('player', 'narrator')),
                body TEXT NOT NULL,
                PRIMARY KEY (playthrough_id, narrator_id, entry_id),
                FOREIGN KEY (playthrough_id, narrator_id, parent_id)
                    REFERENCES core_narrator_transcript (playthrough_id, narrator_id, entry_id)
            )
            SQL);
        $this->addSql(<<<'SQL'
            CREATE TABLE core_narrator_checkpoint (
                playthrough_id UUID NOT NULL REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE,
                token UUID NOT NULL,
                parent_token UUID,
                operation_id UUID NOT NULL,
                session_id UUID NOT NULL,
                action TEXT NOT NULL,
                input_digest CHAR(64) NOT NULL,
                manifest JSONB NOT NULL,
                PRIMARY KEY (playthrough_id, token),
                UNIQUE (playthrough_id, operation_id),
                FOREIGN KEY (playthrough_id, parent_token)
                    REFERENCES core_narrator_checkpoint (playthrough_id, token)
            )
            SQL);
        $this->addSql(<<<'SQL'
            CREATE TABLE core_narrator_generation (
                playthrough_id UUID NOT NULL REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE,
                operation_id UUID NOT NULL,
                PRIMARY KEY (playthrough_id, operation_id)
            )
            SQL);
    }

    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_narrator_generation');
        $this->addSql('DROP TABLE core_narrator_checkpoint');
        $this->addSql('DROP TABLE core_narrator_transcript');
        $this->addSql('DROP TABLE core_narrator_definition');
    }
}
