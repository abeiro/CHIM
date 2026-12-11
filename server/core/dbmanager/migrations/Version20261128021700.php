<?php

/**
 * Lets core_action_receipt store a hire_ferry outcome.
 *
 * It runs after the Hire Carriage receipt check (Version20261128021600). The new check
 * starts from the names this server already ships, including hire_carriage, unions every
 * other action name the live check already quotes, then adds hire_ferry. It does not
 * drop an already allowed name, rewrite an earlier migration, or touch trade rows.
 *
 * The table already holds one terminal report per marked dialogue.action.
 * A second run changes nothing once hire_ferry is in place; dropping the
 * constraint first makes that run safe. Rollback removes only hire_ferry.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128021700 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow hire_ferry on core_action_receipt';
    }

    /**
     * Replaces the action check so a hire_ferry receipt can be stored.
     */
    public function up(Schema $schema): void
    {
        $this->replaceActionCheck(true);
    }

    /**
     * Restores the previous action check. Stored hire_ferry outcomes prevent rollback.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_action_receipt WHERE action = 'hire_ferry') THEN "
            . "RAISE EXCEPTION 'hire_ferry outcomes prevent action receipt rollback'; "
            . 'END IF; END $$'
        );
        $this->replaceActionCheck(false);
    }

    /**
     * Unions action names already quoted by the live check, then adds or removes hire_ferry.
     *
     * The check preserves hire_carriage, the preceding core receipt actions, and any additional live action names.
     */
    private function replaceActionCheck(bool $includeHireFerry): void
    {
        $include = $includeHireFerry ? 'true' : 'false';
        $this->addSql(str_replace('INCLUDE_HIRE_FERRY', $include, <<<'SQL'
DO $$
DECLARE
    allowed text[] := ARRAY['inspect', 'inspect_surroundings', 'check_inventory', 'end_conversation',
        'sheathe_weapon', 'come_closer', 'equip_gear', 'forgive_crime', 'open_inventory', 'accept_gift',
        'add_bounty', 'pay_bounty', 'training', 'arrest_player', 'consume', 'give_gold_to', 'give_item_to',
        'use_soulgaze', 'follow_actor', 'rent_room', 'hire_carriage', 'follow_player', 'wait_here', 'end_order', 'take_seat'];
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
            IF existing <> 'text' AND existing <> 'hire_ferry' AND NOT existing = ANY (allowed) THEN
                allowed := array_append(allowed, existing);
            END IF;
        END LOOP;
        FOR token IN
            SELECT btrim(part)
            FROM regexp_matches(definition, $pat$\{([^{}]*)\}$pat$, 'g') AS captured(body),
                 LATERAL unnest(string_to_array((captured.body)[1], ',')) AS part
        LOOP
            IF token ~ '^[a-z][a-z0-9_]*$' AND token <> 'hire_ferry' AND NOT token = ANY (allowed) THEN
                allowed := array_append(allowed, token);
            END IF;
        END LOOP;
    END IF;
    IF INCLUDE_HIRE_FERRY THEN
        allowed := array_append(allowed, 'hire_ferry');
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
