<?php

/**
 * Adds core_action_offer_capture.unfulfilled_intent and the indexes the action-outcome prompt reads.
 *
 * unfulfilled_intent is the action the dialogue model named on that direct line when the resolver
 * ran and no game action was sent. It is null on every other row. The two indexes serve the read of
 * one NPC's recent rows in one load session (NpcActionOutcomes). Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261204120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_action_offer_capture.unfulfilled_intent and action-outcome indexes';
    }

    /**
     * Adds the column with its check, then the two indexes. Each statement skips what already exists.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_action_offer_capture ADD COLUMN IF NOT EXISTS unfulfilled_intent TEXT NULL '
            . 'CONSTRAINT core_action_offer_capture_unfulfilled CHECK ('
            . 'unfulfilled_intent IS NULL OR char_length(unfulfilled_intent) BETWEEN 1 AND 160)'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_action_offer_capture_recent_idx '
            . 'ON core_action_offer_capture (playthrough_id, session_id, character_id, created_at)'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_action_receipt_recent_idx '
            . 'ON core_action_receipt (playthrough_id, session_id, character_id, created_at)'
        );
    }

    /**
     * Drops the indexes and the column. Captures and receipts are otherwise left as they are.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_action_receipt_recent_idx');
        $this->addSql('DROP INDEX IF EXISTS core_action_offer_capture_recent_idx');
        $this->addSql('ALTER TABLE core_action_offer_capture DROP COLUMN IF EXISTS unfulfilled_intent');
    }
}
