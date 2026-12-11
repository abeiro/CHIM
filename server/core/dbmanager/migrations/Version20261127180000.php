<?php

/**
 * Lets core_action_receipt store a come_closer outcome.
 *
 * The table already holds one terminal report per marked dialogue.action.
 * This only widens the action check. Running it again changes nothing once
 * the new check is in place; dropping the constraint first makes a second run safe.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127180000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow come_closer on core_action_receipt';
    }

    /**
     * Replaces the action check so a come-closer receipt can be stored.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_action');
        $this->addSql(
            'ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_action CHECK '
            . "(action IN ('inspect', 'inspect_surroundings', 'check_inventory', 'end_conversation', 'sheathe_weapon', 'come_closer', 'follow_player', 'wait_here', 'end_order', 'take_seat'))"
        );
    }

    /**
     * Restores the previous action check. Stored come_closer outcomes prevent rollback.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_action_receipt WHERE action = 'come_closer') THEN "
            . "RAISE EXCEPTION 'Come closer outcomes prevent action receipt rollback'; "
            . 'END IF; END $$'
        );
        $this->addSql('ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_action');
        $this->addSql(
            'ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_action CHECK '
            . "(action IN ('inspect', 'inspect_surroundings', 'check_inventory', 'end_conversation', 'sheathe_weapon', 'follow_player', 'wait_here', 'end_order', 'take_seat'))"
        );
    }
}
