<?php

/**
 * Lets core_action_receipt store a cast_known_spell outcome.
 *
 * It runs after the plugin_action receipt check (Version20261128044000). The new
 * check starts from the names this server already ships, unions every other action
 * name the live check already quotes, then adds cast_known_spell. It does not drop
 * an already allowed name, rewrite an earlier migration, or add columns.
 *
 * The spell, target kind and target form stay on the queued dialogue.action result.
 * A receipt repeats that selection and is refused when it differs. The receipt row
 * itself remains the shared owner, outcome and reason. This does not change narrator
 * draft tables or the two-step chat fallback.
 *
 * A second run changes nothing once cast_known_spell is in place; dropping the
 * constraint first makes that run safe. Rollback removes only cast_known_spell.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128045000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow cast_known_spell on core_action_receipt';
    }

    /**
     * Replaces the action check so a cast_known_spell receipt can be stored.
     */
    public function up(Schema $schema): void
    {
        $this->replaceActionCheck(true);
    }

    /**
     * Restores the previous action check. Stored cast_known_spell outcomes prevent rollback.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_action_receipt WHERE action = 'cast_known_spell') THEN "
            . "RAISE EXCEPTION 'cast_known_spell outcomes prevent action receipt rollback'; "
            . 'END IF; END $$'
        );
        $this->replaceActionCheck(false);
    }

    /**
     * Unions action names already quoted by the live check, then adds or removes cast_known_spell.
     *
     * The check preserves plugin_action, go_to_sleep, and any additional live action names.
     */
    private function replaceActionCheck(bool $includeCast): void
    {
        $include = $includeCast ? 'true' : 'false';
        $this->addSql(str_replace('INCLUDE_CAST_KNOWN_SPELL', $include, <<<'SQL'
DO $$
DECLARE
    allowed text[] := ARRAY['inspect', 'inspect_surroundings', 'check_inventory', 'end_conversation',
        'sheathe_weapon', 'come_closer', 'equip_gear', 'forgive_crime', 'open_inventory', 'accept_gift',
        'add_bounty', 'pay_bounty', 'training', 'arrest_player', 'consume', 'give_gold_to', 'give_item_to',
        'use_soulgaze', 'follow_actor', 'rent_room', 'hire_carriage', 'hire_ferry', 'make_follower',
        'follow_player', 'wait_here', 'end_order', 'take_seat', 'go_to_sleep', 'plugin_action'];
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
            IF existing <> 'text' AND existing <> 'cast_known_spell' AND NOT existing = ANY (allowed) THEN
                allowed := array_append(allowed, existing);
            END IF;
        END LOOP;
        FOR token IN
            SELECT btrim(part)
            FROM regexp_matches(definition, $pat$\{([^{}]*)\}$pat$, 'g') AS captured(body),
                 LATERAL unnest(string_to_array((captured.body)[1], ',')) AS part
        LOOP
            IF token ~ '^[a-z][a-z0-9_]*$' AND token <> 'cast_known_spell' AND NOT token = ANY (allowed) THEN
                allowed := array_append(allowed, token);
            END IF;
        END LOOP;
    END IF;
    IF INCLUDE_CAST_KNOWN_SPELL THEN
        allowed := array_append(allowed, 'cast_known_spell');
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
