<?php

/**
 * Lets core_action_receipt store an equip_gear outcome.
 *
 * The table already holds one terminal report per marked dialogue.action.
 * This only widens the action check. Running it again changes nothing once
 * the new check is in place; dropping the constraint first makes a second run safe.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128010000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow equip_gear on core_action_receipt';
    }

    /**
     * Replaces the action check so an equip-gear receipt can be stored.
     */
    public function up(Schema $schema): void
    {
        $this->replaceActionCheck(true);
    }

    /**
     * Restores the previous action check. Stored equip_gear outcomes prevent rollback.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_action_receipt WHERE action = 'equip_gear') THEN "
            . "RAISE EXCEPTION 'Equip gear outcomes prevent action receipt rollback'; "
            . 'END IF; END $$'
        );
        $this->replaceActionCheck(false);
    }

    /** Retains Come Closer if its earlier receipt migration is already present. */
    private function replaceActionCheck(bool $includeEquip): void
    {
        $equip = $includeEquip ? "ARRAY['equip_gear']::text[]" : 'ARRAY[]::text[]';
        $this->addSql(str_replace('EQUIP_ACTIONS', $equip, <<<'SQL'
DO $$
DECLARE
    allowed text[] := ARRAY['inspect', 'inspect_surroundings', 'check_inventory', 'end_conversation',
        'sheathe_weapon', 'follow_player', 'wait_here', 'end_order', 'take_seat'] || EQUIP_ACTIONS;
BEGIN
    IF EXISTS (
        SELECT 1
        FROM pg_constraint
        WHERE conrelid = 'core_action_receipt'::regclass AND conname = 'core_action_receipt_action'
            AND position(quote_literal('come_closer') IN pg_get_constraintdef(oid)) > 0
    ) THEN
        allowed := array_append(allowed, 'come_closer');
    END IF;
    ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_action;
    EXECUTE format('ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_action CHECK (action = ANY (%L::text[]))', allowed);
END
$$
SQL));
    }
}
