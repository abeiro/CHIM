<?php

/**
 * Links distro assistant conversations and turns to DwemerDistro Core's assistant (one unified assistant).
 *
 * core_assistant_conversation.core_conversation_id is the Core conversation a CHIM conversation continues in.
 * core_assistant_turn.core_request_id is the Core request a turn runs as (unique, so a tool callback finds its turn),
 * and data holds the turn's surface flags, its game message and the game action and console commands its tool calls
 * collected. Nullable columns only, so existing rows and the local model loop are unchanged. Safe to run again.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261225090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Link distro assistant conversations and turns to the DwemerDistro Core assistant';
    }

    /**
     * Adds the Core link columns. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_assistant_conversation ADD COLUMN IF NOT EXISTS core_conversation_id UUID NULL');
        $this->addSql('ALTER TABLE core_assistant_turn ADD COLUMN IF NOT EXISTS core_request_id UUID NULL');
        $this->addSql('ALTER TABLE core_assistant_turn ADD COLUMN IF NOT EXISTS data JSONB NULL');
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_assistant_turn_core_request_idx '
            . 'ON core_assistant_turn (core_request_id) WHERE core_request_id IS NOT NULL'
        );
    }

    /**
     * Drops the Core link columns. Safe to run again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_assistant_turn_core_request_idx');
        $this->addSql('ALTER TABLE core_assistant_turn DROP COLUMN IF EXISTS data');
        $this->addSql('ALTER TABLE core_assistant_turn DROP COLUMN IF EXISTS core_request_id');
        $this->addSql('ALTER TABLE core_assistant_conversation DROP COLUMN IF EXISTS core_conversation_id');
    }
}
