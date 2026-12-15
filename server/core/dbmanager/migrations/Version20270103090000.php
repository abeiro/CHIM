<?php

/**
 * Adds core_action_import: the actions modders add without PHP, one row per action.
 *
 * A row is the mod's own definition of one action that runs in game through a Papyrus script: text,
 * category, who may be offered it, its script, its arguments, its confirmation and its offer rules.
 * Rows come from a loose Data/CHIM/<source>_actions.csv the game uploads or a CSV uploaded in the
 * Actions tab, under owner import_<source>. A plugin's own "content.actions" are read from the
 * plugin registry instead, so they follow the plugin's state. The user's edits are not stored here: they stay sparse in
 * core_action_metadata under the same owner and action id, so a re-import with a higher
 * import_version replaces only the mod's defaults. Installation configuration, not save data.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270103090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_action_import for action definitions imported from CSV files';
    }

    /**
     * Creates the table. A second run leaves an existing table in place.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_action_import ('
            . 'owner TEXT NOT NULL, '
            . 'action_id TEXT NOT NULL, '
            . 'import_version INTEGER NOT NULL, '
            . 'origin TEXT NOT NULL, '
            . 'definition JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_action_import_pkey PRIMARY KEY (owner, action_id), '
            . "CONSTRAINT core_action_import_owner CHECK (owner ~ '^import_[a-z0-9]{1,24}$'), "
            . "CONSTRAINT core_action_import_action CHECK (action_id ~ '^[a-z][a-z0-9_]{0,63}$'), "
            . 'CONSTRAINT core_action_import_version CHECK (import_version >= 0), '
            . "CONSTRAINT core_action_import_origin CHECK (origin IN ('game_file', 'upload')), "
            . "CONSTRAINT core_action_import_definition CHECK (jsonb_typeof(definition) = 'object' "
            . 'AND octet_length(definition::text) <= 8000)'
            . ')'
        );
        // One wire name belongs to one owner: the model writes the name alone.
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_action_import_wire_name ON core_action_import (action_id)');
    }

    /**
     * Drops the table. Imported definitions can be imported again from their files.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_action_import');
    }
}
