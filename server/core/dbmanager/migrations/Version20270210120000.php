<?php

/**
 * Marks offline narrator rows a plugin shipped ("content.narrators", plugin API 2.1).
 *
 * plugin_id names the plugin that added the row, or NULL for the player's own and the shipped narrator. plugin_hidden
 * is true while the row is retired only because its plugin is disabled or no longer ships it, so enabling the plugin
 * again shows it again; a narrator the player retired stays retired. Existing rows keep NULL and false. Running it
 * again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270210120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the plugin owner and plugin-hidden marker to offline narrator rows';
    }

    /**
     * Adds the two columns and an index for the plugin's rows.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_narrator_authored ADD COLUMN IF NOT EXISTS plugin_id TEXT DEFAULT NULL');
        $this->addSql('ALTER TABLE core_narrator_authored ADD COLUMN IF NOT EXISTS plugin_hidden BOOLEAN NOT NULL DEFAULT false');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_narrator_authored_plugin_idx ON core_narrator_authored (plugin_id) WHERE plugin_id IS NOT NULL');
    }

    /**
     * Drops the marker; the rows stay as ordinary offline narrators.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_narrator_authored_plugin_idx');
        $this->addSql('ALTER TABLE core_narrator_authored DROP COLUMN IF EXISTS plugin_hidden');
        $this->addSql('ALTER TABLE core_narrator_authored DROP COLUMN IF EXISTS plugin_id');
    }
}
