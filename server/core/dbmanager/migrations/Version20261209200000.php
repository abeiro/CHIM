<?php

/**
 * Drops two unused columns from core_context_event: utterance_id (with its index) and created_at.
 *
 * utterance_id was never sent by the game and never read; the server still accepts the key on the wire and ignores
 * it. created_at was always set to the same value as recorded_at, and its one reader now uses recorded_at.
 * updated_at stays. Every other column keeps its data. The timeline archive trigger copies whole rows with
 * to_jsonb and undo restores only the columns the table still has, so neither needs a change. Running this again
 * changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261209200000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Drop utterance_id and created_at from core_context_event';
    }

    /**
     * Drops the index and both columns. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_context_event_utterance_idx');
        $this->addSql('ALTER TABLE core_context_event DROP COLUMN IF EXISTS utterance_id');
        $this->addSql('ALTER TABLE core_context_event DROP COLUMN IF EXISTS created_at');
    }

    /**
     * Restores both columns and the index; created_at is filled from recorded_at, utterance_id stays empty.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_context_event ADD COLUMN IF NOT EXISTS utterance_id TEXT DEFAULT NULL');
        $this->addSql('ALTER TABLE core_context_event ADD COLUMN IF NOT EXISTS created_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL');
        $this->addSql('UPDATE core_context_event SET created_at = recorded_at WHERE created_at IS NULL');
        $this->addSql('ALTER TABLE core_context_event ALTER COLUMN created_at SET NOT NULL');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_context_event_utterance_idx ON core_context_event (utterance_id)');
    }
}
