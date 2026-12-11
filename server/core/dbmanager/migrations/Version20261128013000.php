<?php

/**
 * Lets core_action_receipt store an open_inventory or accept_gift outcome.
 *
 * It runs after the upstream receipt checks, including forgive_crime
 * (Version20261128012000). The new check starts from those names, unions every
 * other action name the live check already quotes, then adds open_inventory
 * and accept_gift. It does not drop an already allowed name, rewrite an
 * earlier migration, or touch core_come_closer_issued or trade rows.
 *
 * The table already holds one terminal report per marked dialogue.action.
 * A second run changes nothing once both names are in place; dropping the
 * constraint first makes that run safe. Rollback removes only these two names.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128013000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow open_inventory and accept_gift on core_action_receipt';
    }

    /**
     * Replaces the action check so an inventory-menu or gift-menu receipt can be stored.
     */
    public function up(Schema $schema): void
    {
        $this->replaceActionCheck(true);
    }

    /**
     * Restores the previous action check. Stored inventory-menu outcomes prevent rollback.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_action_receipt WHERE action IN ('open_inventory', 'accept_gift')) THEN "
            . "RAISE EXCEPTION 'Open inventory outcomes prevent action receipt rollback'; "
            . 'END IF; END $$'
        );
        $this->replaceActionCheck(false);
    }

    /**
     * Unions action names already quoted by the live check, then adds or removes the two menu actions.
     */
    private function replaceActionCheck(bool $includeMenus): void
    {
        $include = $includeMenus ? 'true' : 'false';
        $this->addSql(str_replace('INCLUDE_MENUS', $include, <<<'SQL'
DO $$
DECLARE
    allowed text[] := ARRAY['inspect', 'inspect_surroundings', 'check_inventory', 'end_conversation',
        'sheathe_weapon', 'come_closer', 'equip_gear', 'forgive_crime', 'follow_player', 'wait_here',
        'end_order', 'take_seat'];
    definition text;
    existing text;
    token text;
BEGIN
    SELECT pg_get_constraintdef(oid) INTO definition
    FROM pg_constraint
    WHERE conrelid = 'core_action_receipt'::regclass AND conname = 'core_action_receipt_action';
    IF definition IS NOT NULL THEN
        FOR existing IN
            SELECT (captured.names)[1]
            FROM regexp_matches(definition, $pat$'([a-z][a-z0-9_]*)'$pat$, 'g') AS captured(names)
        LOOP
            IF existing <> 'text' AND existing <> 'open_inventory' AND existing <> 'accept_gift'
                AND NOT existing = ANY (allowed) THEN
                allowed := array_append(allowed, existing);
            END IF;
        END LOOP;
        FOR token IN
            SELECT btrim(part)
            FROM regexp_matches(definition, $pat$\{([^{}]*)\}$pat$, 'g') AS captured(body),
                 LATERAL unnest(string_to_array((captured.body)[1], ',')) AS part
        LOOP
            IF token ~ '^[a-z][a-z0-9_]*$' AND token <> 'open_inventory' AND token <> 'accept_gift'
                AND NOT token = ANY (allowed) THEN
                allowed := array_append(allowed, token);
            END IF;
        END LOOP;
    END IF;
    IF INCLUDE_MENUS THEN
        allowed := array_append(allowed, 'open_inventory');
        allowed := array_append(allowed, 'accept_gift');
    END IF;
    ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_action;
    EXECUTE format(
        'ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_action CHECK (action = ANY (%L::text[]))',
        allowed
    );
END
$$
SQL));
    }
}
