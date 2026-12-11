<?php

/**
 * Lets core_action_metadata store an extension owner and the wire name it registered.
 *
 * Manifest ids are lowercase words joined by hyphens, up to 64 characters.
 * Wire names start with a letter and may contain capitals. The previous checks
 * kept owners to 32 lowercase characters without hyphens and action ids lowercase,
 * so those registered names could not be stored without folding them together.
 * Existing core rows still match. Running this again replaces the same checks.
 * Downgrade refuses while a stored owner or action id would no longer fit.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128043000 extends AbstractMigration
{
    /**
     * Describes the wider owner and action id checks.
     */
    public function getDescription(): string
    {
        return 'Store extension action metadata under the registered owner and wire name';
    }

    /**
     * Replaces the owner and action id checks. Rows already stored still pass both.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_action_metadata DROP CONSTRAINT IF EXISTS core_action_metadata_owner');
        $this->addSql(
            'ALTER TABLE core_action_metadata ADD CONSTRAINT core_action_metadata_owner CHECK ('
            . "owner ~ '^[a-z][a-z0-9_]{0,31}$'"
            . " OR (char_length(owner) <= 64 AND owner ~ '^[a-z][a-z0-9]*(?:-[a-z0-9]+)*$')"
            . ')'
        );
        $this->addSql('ALTER TABLE core_action_metadata DROP CONSTRAINT IF EXISTS core_action_metadata_action');
        $this->addSql(
            "ALTER TABLE core_action_metadata ADD CONSTRAINT core_action_metadata_action CHECK ("
            . "action_id ~ '^[A-Za-z][A-Za-z0-9_]{0,63}$')"
        );
    }

    /**
     * Restores the previous checks when every stored row still fits them.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF to_regclass('core_action_metadata') IS NOT NULL AND EXISTS ("
            . "SELECT 1 FROM core_action_metadata WHERE owner !~ '^[a-z][a-z0-9_]{0,31}$' "
            . "OR action_id !~ '^[a-z][a-z0-9_]{0,63}$') THEN "
            . "RAISE EXCEPTION 'Action metadata rows use an owner or action id the previous check cannot store'; "
            . 'END IF; END $$'
        );
        $this->addSql('ALTER TABLE core_action_metadata DROP CONSTRAINT IF EXISTS core_action_metadata_owner');
        $this->addSql(
            "ALTER TABLE core_action_metadata ADD CONSTRAINT core_action_metadata_owner CHECK ("
            . "owner ~ '^[a-z][a-z0-9_]{0,31}$')"
        );
        $this->addSql('ALTER TABLE core_action_metadata DROP CONSTRAINT IF EXISTS core_action_metadata_action');
        $this->addSql(
            "ALTER TABLE core_action_metadata ADD CONSTRAINT core_action_metadata_action CHECK ("
            . "action_id ~ '^[a-z][a-z0-9_]{0,63}$')"
        );
    }
}
