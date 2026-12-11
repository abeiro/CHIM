<?php

/**
 * Adds core_action_receipt, one terminal report per marked dialogue.action message.
 *
 * The row is removed with its queue message, so message retention is also the
 * receipt retention. Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127102100 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_action_receipt for one terminal dialogue.action report';
    }

    /**
     * Creates the receipt table. A second run finds it already there and does nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_action_receipt ('
            . 'action_message_id BIGINT NOT NULL, '
            . 'origin_request_id TEXT NOT NULL, '
            . 'chain_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'owner_rid TEXT NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'action TEXT NOT NULL, '
            . 'outcome TEXT NOT NULL, '
            . 'reason TEXT DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (action_message_id), '
            . 'CONSTRAINT core_action_receipt_message_fk FOREIGN KEY (action_message_id) '
            . 'REFERENCES core_message_queue (id) ON DELETE CASCADE, '
            . "CONSTRAINT core_action_receipt_action CHECK (action IN ('inspect', 'follow_player', 'wait_here', 'end_order', 'take_seat')), "
            . "CONSTRAINT core_action_receipt_outcome CHECK (outcome IN ('applied', 'refused', 'cancelled', 'expired', 'failed', 'unknown')), "
            . "CONSTRAINT core_action_receipt_reason CHECK (reason IS NULL OR reason ~ '^[a-z][a-z0-9_]{0,31}$'), "
            . "CONSTRAINT core_action_receipt_owner CHECK (owner_rid ~ '^[0-9A-F]{8}$'), "
            . 'CONSTRAINT core_action_receipt_character CHECK (character_id BETWEEN 1 AND 2147483647)'
            . ')'
        );
    }

    /**
     * Drops the receipt table. Queue messages are left as they are.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_action_receipt');
    }
}
