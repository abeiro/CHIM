<?php

/**
 * Lets core_edit_audit record the delete of a whole save (entity 'save').
 *
 * A deleted playthrough takes its own audit rows with it (ON DELETE CASCADE), so the delete is filed under the
 * playthrough that is active at the time, with entity 'save' and the deleted ID in entity_ids. The entity check keeps
 * every name it allows today and adds 'save'. Running this again changes nothing. Rollback deletes the 'save' audit
 * rows, then puts the check back without it.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261208213000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return "Allow save deletes in core_edit_audit (entity 'save')";
    }

    /**
     * Rebuilds the entity check with 'save' added.
     */
    public function up(Schema $schema): void
    {
        $this->addSql($this->replaceEntityCheck(true));
    }

    /**
     * Removes the save audit rows and the 'save' entity from the check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_edit_audit WHERE entity = 'save'");
        $this->addSql($this->replaceEntityCheck(false));
    }

    /**
     * Keeps every entity name the live check quotes, then adds or removes 'save'. Does nothing without the table.
     */
    private function replaceEntityCheck(bool $includeSave): string
    {
        $sql = <<<'SQL'
DO $$
DECLARE
    allowed text[] := ARRAY['event', 'memory', 'digest'];
    item record;
    token text;
BEGIN
    IF to_regclass('core_edit_audit') IS NULL THEN
        RETURN;
    END IF;
    LOCK TABLE core_edit_audit IN SHARE ROW EXCLUSIVE MODE;
    FOR item IN
        SELECT conname, pg_get_constraintdef(oid) AS definition
        FROM pg_constraint
        WHERE conrelid = 'core_edit_audit'::regclass AND contype = 'c' AND pg_get_constraintdef(oid) ~ '\mentity\M'
    LOOP
        FOR token IN
            SELECT (captured.names)[1] FROM regexp_matches(item.definition, $pat$'([a-z][a-z0-9_]*)'$pat$, 'g') AS captured(names)
        LOOP
            IF token <> 'text' AND token <> 'save' AND NOT token = ANY (allowed) THEN
                allowed := array_append(allowed, token);
            END IF;
        END LOOP;
        EXECUTE format('ALTER TABLE core_edit_audit DROP CONSTRAINT %I', item.conname);
    END LOOP;
    IF INCLUDE_SAVE THEN
        allowed := array_append(allowed, 'save');
    END IF;
    EXECUTE format(
        'ALTER TABLE core_edit_audit ADD CONSTRAINT core_edit_audit_entity_check CHECK (entity = ANY (%L::text[]))',
        allowed
    );
END
$$
SQL;

        return str_replace('INCLUDE_SAVE', $includeSave ? 'true' : 'false', $sql);
    }
}
