<?php

/**
 * Allows the typed narrator action receipts in the shared action outcome table.
 *
 * narrator_spawn_item, narrator_give_gold and narrator_teleport are offered on a private narrator turn, which has
 * no NPC, so their rows store no character: character_id becomes nullable, and the character check allows null
 * only for those three actions. NPC receipts keep a character from 1 to 2147483647. When the table still has the
 * action list check, it keeps every name that check allows and adds the three; when the check is absent (the action
 * list is owned by code), none is created. Running this again changes nothing. Rollback is refused
 * while a narrator receipt is stored.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261208120000 extends AbstractMigration
{
    /** The narrator actions this migration admits. */
    private const NARRATOR_ACTIONS = ['narrator_spawn_item', 'narrator_give_gold', 'narrator_teleport'];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow narrator action receipts on core_action_receipt';
    }

    /**
     * Widens the action check, then lets a narrator receipt store no character.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->replaceActionCheck(true);
        $this->addSql('ALTER TABLE core_action_receipt ALTER COLUMN character_id DROP NOT NULL');
        $this->addSql('ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_character');
        $this->addSql(
            'ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_character CHECK ('
            // Spelled out with IS NOT NULL: a CHECK that evaluates to NULL passes, so a bare range would admit any null.
            . '(character_id IS NOT NULL AND character_id BETWEEN 1 AND 2147483647) OR (character_id IS NULL AND action IN ('
            . $this->quotedNames() . ')))'
        );
    }

    /**
     * Restores the required character and the previous action check. Stored narrator receipts prevent rollback.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_action_receipt IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . 'IF EXISTS (SELECT 1 FROM core_action_receipt WHERE character_id IS NULL OR action IN (' . $this->quotedNames() . ')) THEN '
            . "RAISE EXCEPTION 'narrator action outcomes prevent action receipt rollback'; "
            . 'END IF; END $$'
        );
        $this->addSql('ALTER TABLE core_action_receipt DROP CONSTRAINT IF EXISTS core_action_receipt_character');
        $this->addSql('ALTER TABLE core_action_receipt ALTER COLUMN character_id SET NOT NULL');
        $this->addSql(
            'ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_character CHECK (character_id BETWEEN 1 AND 2147483647)'
        );
        $this->replaceActionCheck(false);
    }

    /**
     * The narrator action names as an SQL list of literals.
     */
    private function quotedNames(): string
    {
        return implode(', ', array_map(static fn (string $name): string => "'" . $name . "'", self::NARRATOR_ACTIONS));
    }

    /**
     * Keeps every action name the live check quotes, then adds or removes the narrator actions. Does nothing when
     * there is no live check, so a later-dated migration never brings back a check another migration dropped.
     */
    private function replaceActionCheck(bool $includeNarrator): void
    {
        $sql = <<<'SQL'
DO $$
DECLARE
    narrator text[] := ARRAY[NARRATOR_NAMES];
    allowed text[] := ARRAY['inspect', 'follow_player', 'wait_here', 'end_order', 'take_seat'];
    definition text;
    token text;
BEGIN
    SELECT pg_get_constraintdef(oid) INTO definition
    FROM pg_constraint
    WHERE conrelid = 'core_action_receipt'::regclass AND conname = 'core_action_receipt_action';
    IF definition IS NOT NULL THEN
        FOR token IN
            SELECT (captured.names)[1]
            FROM regexp_matches(definition, $pat$'([a-z][a-z0-9_]*)'$pat$, 'g') AS captured(names)
        LOOP
            IF token <> 'text' AND NOT token = ANY (narrator) AND NOT token = ANY (allowed) THEN
                allowed := array_append(allowed, token);
            END IF;
        END LOOP;
        FOR token IN
            SELECT btrim(part)
            FROM regexp_matches(definition, $pat$\{([^{}]*)\}$pat$, 'g') AS captured(body),
                 LATERAL unnest(string_to_array((captured.body)[1], ',')) AS part
        LOOP
            IF token ~ '^[a-z][a-z0-9_]*$' AND NOT token = ANY (narrator) AND NOT token = ANY (allowed) THEN
                allowed := array_append(allowed, token);
            END IF;
        END LOOP;
    END IF;
    -- No live check means the code owns the action list (the declarative registry dropped it): leave it absent.
    IF definition IS NULL THEN
        RETURN;
    END IF;
    IF INCLUDE_NARRATOR THEN
        allowed := allowed || narrator;
    END IF;
    ALTER TABLE core_action_receipt DROP CONSTRAINT core_action_receipt_action;
    EXECUTE format(
        'ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_action CHECK (action = ANY (%L::text[]))',
        allowed
    );
END
$$
SQL;
        $this->addSql(str_replace(
            ['NARRATOR_NAMES', 'INCLUDE_NARRATOR'],
            [$this->quotedNames(), $includeNarrator ? 'true' : 'false'],
            $sql
        ));
    }
}
