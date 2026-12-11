<?php

/**
 * Lets core_action_receipt store a go_to_sleep outcome.
 *
 * It runs after the make_follower receipt check (Version20261128021800). The new check
 * starts from the names this server already ships, including make_follower, unions every
 * other action name the live check already quotes, then adds go_to_sleep. It does not
 * drop an already allowed name, rewrite an earlier migration, or touch trade rows.
 *
 * The table already holds one terminal report per marked dialogue.action.
 * A second run changes nothing once go_to_sleep is in place; dropping the
 * constraint first makes that run safe. Rollback removes only go_to_sleep.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128022100 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow go_to_sleep on core_action_receipt';
    }

    /**
     * Replaces the action check so a go_to_sleep receipt can be stored.
     */
    public function up(Schema $schema): void
    {
        $this->replaceActionCheck(true);
    }

    /**
     * Restores the previous action check. Stored go_to_sleep outcomes prevent rollback.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_action_receipt WHERE action = 'go_to_sleep') THEN "
            . "RAISE EXCEPTION 'go_to_sleep outcomes prevent action receipt rollback'; "
            . 'END IF; END $$'
        );
        $this->replaceActionCheck(false);
    }

    /**
     * Unions action names already quoted by the live check, then adds or removes go_to_sleep.
     *
     * The check preserves make_follower, the preceding core receipt actions, and any additional live action names.
     */
    private function replaceActionCheck(bool $includeGoToSleep): void
    {
        $include = $includeGoToSleep ? 'true' : 'false';
        $this->addSql(str_replace('INCLUDE_GO_TO_SLEEP', $include, <<<'SQL'
DO $$
DECLARE
    allowed text[] := ARRAY['inspect', 'inspect_surroundings', 'check_inventory', 'end_conversation',
        'sheathe_weapon', 'come_closer', 'equip_gear', 'forgive_crime', 'open_inventory', 'accept_gift',
        'add_bounty', 'pay_bounty', 'training', 'arrest_player', 'consume', 'give_gold_to', 'give_item_to',
        'use_soulgaze', 'follow_actor', 'rent_room', 'hire_carriage', 'hire_ferry', 'make_follower',
        'follow_player', 'wait_here', 'end_order', 'take_seat'];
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
            IF existing <> 'text' AND existing <> 'go_to_sleep' AND NOT existing = ANY (allowed) THEN
                allowed := array_append(allowed, existing);
            END IF;
        END LOOP;
        FOR token IN
            SELECT btrim(part)
            FROM regexp_matches(definition, $pat$\{([^{}]*)\}$pat$, 'g') AS captured(body),
                 LATERAL unnest(string_to_array((captured.body)[1], ',')) AS part
        LOOP
            IF token ~ '^[a-z][a-z0-9_]*$' AND token <> 'go_to_sleep' AND NOT token = ANY (allowed) THEN
                allowed := array_append(allowed, token);
            END IF;
        END LOOP;
    END IF;
    IF INCLUDE_GO_TO_SLEEP THEN
        allowed := array_append(allowed, 'go_to_sleep');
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
