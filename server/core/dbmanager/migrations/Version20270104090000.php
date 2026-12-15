<?php

/**
 * Splits action storage into the shipped defaults (core_action) and everything the user or a mod adds
 * (core_action_custom), read together through the core_action_combined view.
 *
 * core_action has one row per built-in action with its shipped defaults. It is written only from the code
 * definitions, by ActionBase::sync() in postUp() and again when the shipped defaults change; user edits never
 * write it. core_action_custom holds the sparse user overrides and offer policy of every action, with the row
 * revision, and every imported CSV action's own definition beside them, so a re-import replaces the definition
 * and keeps the user's edits. Both old tables (core_action_metadata, core_action_import) are copied in, every
 * row with its revision, overrides, policy and import, then dropped, all in the migration's one transaction.
 * Running it again on a migrated database copies nothing and drops nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Chim\Managers\ActionsManager\ActionBase;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270104090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Store shipped action defaults in core_action and user and mod data in core_action_custom';
    }

    /**
     * Creates both tables, copies the old rows in, drops the old tables and creates the combined view.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_action ('
            . 'action_id TEXT NOT NULL, '
            . "owner TEXT NOT NULL DEFAULT 'core', "
            . 'label TEXT NOT NULL, '
            . 'summary TEXT NOT NULL, '
            . 'description TEXT NOT NULL, '
            . "return_message TEXT NOT NULL DEFAULT '', "
            . 'category TEXT NOT NULL, '
            . 'enabled BOOLEAN NOT NULL, '
            . 'confirmation TEXT, '
            . 'cooldown_seconds INTEGER, '
            . "policy JSONB NOT NULL DEFAULT '{}'::jsonb, "
            . "settings JSONB NOT NULL DEFAULT '{}'::jsonb, "
            . 'defaults_hash TEXT NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_action_pkey PRIMARY KEY (action_id), '
            . "CONSTRAINT core_action_owner CHECK (owner = 'core'), "
            . "CONSTRAINT core_action_action CHECK (action_id ~ '^[A-Za-z][A-Za-z0-9_]{0,63}$'), "
            . "CONSTRAINT core_action_confirmation CHECK (confirmation IS NULL OR confirmation IN ('none', 'ask')), "
            . 'CONSTRAINT core_action_cooldown CHECK (cooldown_seconds IS NULL OR cooldown_seconds >= 0), '
            . "CONSTRAINT core_action_policy CHECK (jsonb_typeof(policy) = 'object' AND octet_length(policy::text) <= 8000), "
            . "CONSTRAINT core_action_settings CHECK (jsonb_typeof(settings) = 'object' AND octet_length(settings::text) <= 4000)"
            . ')'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_action_custom ('
            . 'owner TEXT NOT NULL, '
            . 'action_id TEXT NOT NULL, '
            . 'revision BIGINT NOT NULL DEFAULT 0, '
            . "overrides JSONB NOT NULL DEFAULT '{}'::jsonb, "
            . "policy JSONB NOT NULL DEFAULT '{}'::jsonb, "
            . 'definition JSONB, '
            . 'import_version INTEGER, '
            . 'origin TEXT, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_action_custom_pkey PRIMARY KEY (owner, action_id), '
            . 'CONSTRAINT core_action_custom_owner CHECK ('
            . "owner ~ '^[a-z][a-z0-9_]{0,31}$'"
            . " OR (char_length(owner) <= 64 AND owner ~ '^[a-z][a-z0-9]*(?:-[a-z0-9]+)*$')), "
            . "CONSTRAINT core_action_custom_action CHECK (action_id ~ '^[A-Za-z][A-Za-z0-9_]{0,63}$'), "
            . 'CONSTRAINT core_action_custom_revision CHECK (revision >= 0), '
            . "CONSTRAINT core_action_custom_overrides CHECK (jsonb_typeof(overrides) = 'object' AND octet_length(overrides::text) <= 4000), "
            . "CONSTRAINT core_action_custom_policy CHECK (jsonb_typeof(policy) = 'object' AND octet_length(policy::text) <= 8000), "
            // An imported row carries its definition, version and origin together, and only under an import owner.
            . 'CONSTRAINT core_action_custom_import CHECK ((definition IS NULL AND import_version IS NULL AND origin IS NULL) OR ('
            . "jsonb_typeof(definition) = 'object' AND octet_length(definition::text) <= 8000 "
            . "AND import_version >= 0 AND origin IN ('game_file', 'upload') AND owner ~ '^import_[a-z0-9]{1,24}$'))"
            . ')'
        );
        // One imported wire name belongs to one owner: the model writes the name alone.
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_action_custom_imported_name ON core_action_custom (action_id) WHERE definition IS NOT NULL'
        );

        $schemaManager = $this->connection->createSchemaManager();
        if ($schemaManager->tablesExist(['core_action_import'])) {
            $this->addSql(
                'INSERT INTO core_action_custom (owner, action_id, definition, import_version, origin, created_at, updated_at) '
                . 'SELECT owner, action_id, definition, import_version, origin, created_at, updated_at FROM core_action_import '
                . 'ON CONFLICT (owner, action_id) DO NOTHING'
            );
        }
        if ($schemaManager->tablesExist(['core_action_metadata'])) {
            $hasPolicy = array_key_exists('policy', $schemaManager->listTableColumns('core_action_metadata'));
            // A user edit of an imported action joins that action's row; any other edit is a row of its own.
            $this->addSql(
                'INSERT INTO core_action_custom (owner, action_id, revision, overrides, policy, updated_at) '
                . 'SELECT owner, action_id, revision, overrides, ' . ($hasPolicy ? 'policy' : "'{}'::jsonb") . ', updated_at '
                . 'FROM core_action_metadata '
                . 'ON CONFLICT (owner, action_id) DO UPDATE SET revision = EXCLUDED.revision, overrides = EXCLUDED.overrides, '
                . 'policy = EXCLUDED.policy, updated_at = GREATEST(core_action_custom.updated_at, EXCLUDED.updated_at)'
            );
        }
        $this->addSql('DROP TABLE IF EXISTS core_action_import');
        $this->addSql('DROP TABLE IF EXISTS core_action_metadata');
        $this->addSql(self::COMBINED_VIEW);
    }

    /**
     * Seeds core_action from the code definitions inside the migration's transaction, once the table exists.
     */
    public function postUp(Schema $schema): void
    {
        ActionBase::sync($this->connection);
    }

    /**
     * Restores the two old tables from core_action_custom, then drops the view and both new tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_action_metadata ('
            . 'owner TEXT NOT NULL, action_id TEXT NOT NULL, revision BIGINT NOT NULL, overrides JSONB NOT NULL, '
            . "updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, policy JSONB NOT NULL DEFAULT '{}'::jsonb, "
            . 'CONSTRAINT core_action_metadata_pkey PRIMARY KEY (owner, action_id), '
            . 'CONSTRAINT core_action_metadata_owner CHECK ('
            . "owner ~ '^[a-z][a-z0-9_]{0,31}$'"
            . " OR (char_length(owner) <= 64 AND owner ~ '^[a-z][a-z0-9]*(?:-[a-z0-9]+)*$')), "
            . "CONSTRAINT core_action_metadata_action CHECK (action_id ~ '^[A-Za-z][A-Za-z0-9_]{0,63}$'), "
            . 'CONSTRAINT core_action_metadata_revision CHECK (revision >= 1), '
            . "CONSTRAINT core_action_metadata_overrides CHECK (jsonb_typeof(overrides) = 'object' AND octet_length(overrides::text) <= 4000), "
            . "CONSTRAINT core_action_metadata_policy CHECK (jsonb_typeof(policy) = 'object' AND octet_length(policy::text) <= 8000)"
            . ')'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_action_import ('
            . 'owner TEXT NOT NULL, action_id TEXT NOT NULL, import_version INTEGER NOT NULL, origin TEXT NOT NULL, '
            . 'definition JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_action_import_pkey PRIMARY KEY (owner, action_id), '
            . "CONSTRAINT core_action_import_owner CHECK (owner ~ '^import_[a-z0-9]{1,24}$'), "
            . "CONSTRAINT core_action_import_action CHECK (action_id ~ '^[a-z][a-z0-9_]{0,63}$'), "
            . 'CONSTRAINT core_action_import_version CHECK (import_version >= 0), '
            . "CONSTRAINT core_action_import_origin CHECK (origin IN ('game_file', 'upload')), "
            . "CONSTRAINT core_action_import_definition CHECK (jsonb_typeof(definition) = 'object' AND octet_length(definition::text) <= 8000)"
            . ')'
        );
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_action_import_wire_name ON core_action_import (action_id)');
        $this->addSql(
            "DO \$\$ BEGIN IF to_regclass('core_action_custom') IS NOT NULL THEN "
            . 'INSERT INTO core_action_metadata (owner, action_id, revision, overrides, policy, updated_at) '
            . 'SELECT owner, action_id, revision, overrides, policy, updated_at FROM core_action_custom WHERE revision >= 1 '
            . 'ON CONFLICT (owner, action_id) DO NOTHING; '
            . 'INSERT INTO core_action_import (owner, action_id, import_version, origin, definition, created_at, updated_at) '
            . 'SELECT owner, action_id, import_version, origin, definition, created_at, updated_at FROM core_action_custom '
            . 'WHERE definition IS NOT NULL ON CONFLICT (owner, action_id) DO NOTHING; '
            . 'END IF; END $$'
        );
        $this->addSql('DROP VIEW IF EXISTS core_action_combined');
        $this->addSql('DROP TABLE IF EXISTS core_action_custom');
        $this->addSql('DROP TABLE IF EXISTS core_action');
    }

    /**
     * Every action once: a built-in with its shipped defaults and any user row, or a user or mod row alone.
     * revision is 0, and overrides and policy are empty objects, when nothing is stored for the action.
     */
    private const COMBINED_VIEW = 'CREATE OR REPLACE VIEW core_action_combined AS SELECT '
        . 'COALESCE(c.owner, b.owner) AS owner, '
        . 'COALESCE(c.action_id, b.action_id) AS action_id, '
        . '(b.action_id IS NOT NULL) AS vanilla, '
        . 'b.label, b.summary, b.description, b.return_message, b.category, b.enabled, b.confirmation, '
        . 'b.cooldown_seconds, b.policy AS base_policy, b.settings, '
        . 'c.definition, c.import_version, c.origin, '
        . "COALESCE(c.overrides, '{}'::jsonb) AS overrides, "
        . "COALESCE(c.policy, '{}'::jsonb) AS policy, "
        . 'COALESCE(c.revision, 0) AS revision, '
        . 'COALESCE(c.updated_at, b.updated_at) AS updated_at '
        . 'FROM core_action b FULL OUTER JOIN core_action_custom c ON c.owner = b.owner AND c.action_id = b.action_id';
}
