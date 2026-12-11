<?php

/**
 * Stores sparse overrides of owner-declared action metadata.
 *
 * One row is one owner and one stable action ID. The override object holds
 * only fields that differ from the owner's defaults, so a missing row means
 * every field is still the default and the revision is 0. Running these
 * statements again changes nothing. A rollback drops the table only while
 * it is empty; stored overrides are authored configuration.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127140000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_action_metadata for sparse, revision-checked action overrides';
    }

    /**
     * Creates the table. A second run leaves an existing table in place.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_action_metadata ('
            . 'owner TEXT NOT NULL, '
            . 'action_id TEXT NOT NULL, '
            . 'revision BIGINT NOT NULL, '
            . 'overrides JSONB NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_action_metadata_pkey PRIMARY KEY (owner, action_id), '
            . "CONSTRAINT core_action_metadata_owner CHECK (owner ~ '^[a-z][a-z0-9_]{0,31}$'), "
            . "CONSTRAINT core_action_metadata_action CHECK (action_id ~ '^[a-z][a-z0-9_]{0,63}$'), "
            . 'CONSTRAINT core_action_metadata_revision CHECK (revision >= 1), '
            . "CONSTRAINT core_action_metadata_overrides CHECK ("
            . "jsonb_typeof(overrides) = 'object' AND octet_length(overrides::text) <= 4000)"
            . ')'
        );
    }

    /**
     * Drops the table only while no override is stored.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF to_regclass('core_action_metadata') IS NOT NULL THEN "
            . 'LOCK TABLE core_action_metadata IN SHARE ROW EXCLUSIVE MODE; '
            . "IF EXISTS (SELECT 1 FROM core_action_metadata WHERE overrides <> '{}'::jsonb) THEN "
            . "RAISE EXCEPTION 'Action metadata overrides are stored and are not dropped by a rollback'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('DROP TABLE IF EXISTS core_action_metadata');
    }
}
