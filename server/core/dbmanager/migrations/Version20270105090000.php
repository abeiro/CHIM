<?php

/**
 * Removes the action CSV import from core_action_custom: plugins are now the only way to ship custom actions.
 *
 * Rows under an import_<source> owner (a CSV file's actions and the user's edits of them) are deleted, and the
 * definition, import_version and origin columns that held a CSV action's own values are dropped with their check
 * and index. A plugin's content.actions are read from the plugin folder, so they never had a row of their own here;
 * the user's edits of them, and of every built-in, stay as they are. core_action_combined is rebuilt without the
 * dropped columns. Running it again deletes and drops nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270105090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Remove imported CSV actions and their columns from core_action_custom';
    }

    /**
     * Deletes the import rows, drops the import columns and rebuilds the combined view.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_action_custom WHERE owner LIKE 'import\\_%'");
        $this->addSql('DROP VIEW IF EXISTS core_action_combined');
        $this->addSql('DROP INDEX IF EXISTS core_action_custom_imported_name');
        $this->addSql('ALTER TABLE core_action_custom DROP CONSTRAINT IF EXISTS core_action_custom_import');
        $this->addSql('ALTER TABLE core_action_custom DROP COLUMN IF EXISTS definition, DROP COLUMN IF EXISTS import_version, '
            . 'DROP COLUMN IF EXISTS origin');
        $this->addSql('CREATE VIEW core_action_combined AS SELECT '
            . 'COALESCE(c.owner, b.owner) AS owner, '
            . 'COALESCE(c.action_id, b.action_id) AS action_id, '
            . '(b.action_id IS NOT NULL) AS vanilla, '
            . 'b.label, b.summary, b.description, b.return_message, b.category, b.enabled, b.confirmation, '
            . 'b.cooldown_seconds, b.policy AS base_policy, b.settings, '
            . "COALESCE(c.overrides, '{}'::jsonb) AS overrides, "
            . "COALESCE(c.policy, '{}'::jsonb) AS policy, "
            . 'COALESCE(c.revision, 0) AS revision, '
            . 'COALESCE(c.updated_at, b.updated_at) AS updated_at '
            . 'FROM core_action b FULL OUTER JOIN core_action_custom c ON c.owner = b.owner AND c.action_id = b.action_id');
    }

    /**
     * Puts the empty import columns, their check and index, and the view that lists them back. Deleted rows stay deleted.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP VIEW IF EXISTS core_action_combined');
        $this->addSql('ALTER TABLE core_action_custom ADD COLUMN IF NOT EXISTS definition JSONB, '
            . 'ADD COLUMN IF NOT EXISTS import_version INTEGER, ADD COLUMN IF NOT EXISTS origin TEXT');
        $this->addSql('ALTER TABLE core_action_custom ADD CONSTRAINT core_action_custom_import CHECK ('
            . '(definition IS NULL AND import_version IS NULL AND origin IS NULL) OR ('
            . "jsonb_typeof(definition) = 'object' AND octet_length(definition::text) <= 8000 "
            . "AND import_version >= 0 AND origin IN ('game_file', 'upload') AND owner ~ '^import_[a-z0-9]{1,24}$'))");
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_action_custom_imported_name ON core_action_custom (action_id) WHERE definition IS NOT NULL'
        );
        $this->addSql('CREATE VIEW core_action_combined AS SELECT '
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
            . 'FROM core_action b FULL OUTER JOIN core_action_custom c ON c.owner = b.owner AND c.action_id = b.action_id');
    }
}
