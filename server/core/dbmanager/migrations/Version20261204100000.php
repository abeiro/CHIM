<?php

/**
 * Moves the list of receipt actions out of the database and into code (F39).
 *
 * core_action_receipt.action had a CHECK naming every action that may report an outcome, so each new action
 * needed a migration that widened it. ActionDefinitions::receiptActions() is now that list: the receipt route
 * refuses any other action, and a receipt must still match the action stored on its queued message.
 *
 * This drops core_action_receipt_action and adds core_action_receipt_action_format, which keeps only the
 * shape of a wire name. Running it again changes nothing. A fresh install reaches the same end state after
 * the earlier migrations create and widen the old CHECK.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261204100000 extends AbstractMigration
{
    /** The receipt actions when this migration was written. down() restores a list CHECK from these. */
    private const ACTIONS_AT_MIGRATION = [
        'inspect', 'inspect_surroundings', 'check_inventory', 'end_conversation', 'sheathe_weapon', 'come_closer',
        'equip_gear', 'forgive_crime', 'open_inventory', 'accept_gift', 'add_bounty', 'pay_bounty', 'training',
        'arrest_player', 'consume', 'give_gold_to', 'give_item_to', 'use_soulgaze', 'follow_actor', 'rent_room',
        'hire_carriage', 'hire_ferry', 'make_follower', 'follow_player', 'wait_here', 'end_order', 'take_seat',
        'go_to_sleep', 'cast_known_spell', 'plugin_action', 'toast',
    ];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Replace the core_action_receipt action CHECK with a name-format CHECK; the action list moves to code';
    }

    /**
     * Drops the action list CHECK and adds the format CHECK, unless it is already there.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_action');
        $this->addSql(<<<'SQL'
DO $$
BEGIN
    IF NOT EXISTS (
        SELECT 1 FROM pg_constraint
        WHERE conrelid = 'core_action_receipt'::regclass AND conname = 'core_action_receipt_action_format'
    ) THEN
        ALTER TABLE core_action_receipt
            ADD CONSTRAINT core_action_receipt_action_format CHECK (action ~ '^[a-z][a-z0-9_]{0,63}$');
    END IF;
END
$$
SQL);
    }

    /**
     * Restores a list CHECK: the actions known when this was written, plus every action already stored.
     *
     * A row stored under a later action therefore never blocks the rollback.
     */
    public function down(Schema $schema): void
    {
        $known = "ARRAY['" . implode("', '", self::ACTIONS_AT_MIGRATION) . "']::text[]";
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(<<<SQL
DO \$\$
DECLARE
    allowed text[] := {$known};
    stored text;
BEGIN
    FOR stored IN SELECT DISTINCT action FROM core_action_receipt LOOP
        IF NOT stored = ANY (allowed) THEN
            allowed := array_append(allowed, stored);
        END IF;
    END LOOP;
    ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_action;
    EXECUTE format(
        'ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_action CHECK (action = ANY (%L::text[]))',
        allowed
    );
END
\$\$
SQL);
        $this->addSql('ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_action_format');
    }
}
