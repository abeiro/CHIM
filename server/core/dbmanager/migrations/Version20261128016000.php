<?php

/**
 * Lets core_action_receipt store a training outcome.
 *
 * It runs after the add-bounty receipt check (Version20261128014000). Pay bounty,
 * when that later check is already applied, sorts before this one. The new check
 * starts from the names this server already ships, unions every other action name
 * the live check already quotes, including pay_bounty when that name is present,
 * then adds training. It does not drop an already allowed name, rewrite an earlier
 * migration, or touch core_come_closer_issued or trade rows.
 *
 * The table already holds one terminal report per marked dialogue.action.
 * A second run changes nothing once training is in place; dropping the
 * constraint first makes that run safe. Rollback removes only training.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128016000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow training on core_action_receipt';
    }

    /**
     * Replaces the action check so a training-menu receipt can be stored.
     */
    public function up(Schema $schema): void
    {
        $this->replaceActionCheck(true);
    }

    /**
     * Restores the previous action check. Stored training outcomes prevent rollback.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_action_receipt WHERE action = 'training') THEN "
            . "RAISE EXCEPTION 'Training outcomes prevent action receipt rollback'; "
            . 'END IF; END $$'
        );
        $this->replaceActionCheck(false);
    }

    /**
     * Unions action names already quoted by the live check, then adds or removes training.
     *
     * pay_bounty is not seeded here. A live check that already allows it keeps that name.
     */
    private function replaceActionCheck(bool $includeTraining): void
    {
        $include = $includeTraining ? 'true' : 'false';
        $this->addSql(str_replace('INCLUDE_TRAINING', $include, <<<'SQL'
DO $$
DECLARE
    allowed text[] := ARRAY['inspect', 'inspect_surroundings', 'check_inventory', 'end_conversation',
        'sheathe_weapon', 'come_closer', 'equip_gear', 'forgive_crime', 'open_inventory', 'accept_gift',
        'add_bounty', 'follow_player', 'wait_here', 'end_order', 'take_seat'];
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
            IF existing <> 'text' AND existing <> 'training' AND NOT existing = ANY (allowed) THEN
                allowed := array_append(allowed, existing);
            END IF;
        END LOOP;
        FOR token IN
            SELECT btrim(part)
            FROM regexp_matches(definition, $pat$\{([^{}]*)\}$pat$, 'g') AS captured(body),
                 LATERAL unnest(string_to_array((captured.body)[1], ',')) AS part
        LOOP
            IF token ~ '^[a-z][a-z0-9_]*$' AND token <> 'training' AND NOT token = ANY (allowed) THEN
                allowed := array_append(allowed, token);
            END IF;
        END LOOP;
    END IF;
    IF INCLUDE_TRAINING THEN
        allowed := array_append(allowed, 'training');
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
