<?php

/**
 * Adds the records of what plugins changed in core's data through core().
 *
 * core_plugin_event_mark holds a plugin's hide and note on a context event. Core's event row never changes: the
 * dialogue history leaves a hidden event out and adds the note, while that plugin is enabled. A mark goes with its
 * event, as an event tag does.
 *
 * core_plugin_change holds one row per plugin and changed thing (an NPC profile, a setting) with what uninstalling
 * the plugin needs to put it back.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270223120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add plugin event marks and plugin change records';
    }

    /**
     * Creates both tables and the event index of the marks.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_plugin_event_mark ('
            . 'plugin_id TEXT NOT NULL, '
            . 'event_id BIGINT NOT NULL, '
            . 'hidden BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'note TEXT NULL CHECK (note IS NULL OR char_length(note) BETWEEN 1 AND 300), '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (plugin_id, event_id), '
            . 'CONSTRAINT core_plugin_event_mark_event_fk FOREIGN KEY (event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_plugin_event_mark_event ON core_plugin_event_mark (event_id)');
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_plugin_change ('
            . "plugin_id TEXT NOT NULL, kind TEXT NOT NULL CHECK (kind IN ('profile', 'config')), target TEXT NOT NULL, "
            . "value JSONB NOT NULL DEFAULT '{}', "
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (plugin_id, kind, target)'
            . ')'
        );
    }

    /**
     * Drops both tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_plugin_change');
        $this->addSql('DROP TABLE IF EXISTS core_plugin_event_mark');
    }
}
