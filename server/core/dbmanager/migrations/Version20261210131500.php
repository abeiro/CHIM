<?php

/**
 * Adds what extension API 1.5 keeps: per-NPC setting overrides and the save-aware extension store.
 *
 * core_extensions.npc_settings holds the per-NPC overrides of settings an
 * extension declares "per_npc": {"<setting>": {"<character_id>": value}}.
 *
 * core_extension_save_store is the store behind ExtensionContext::saveStore():
 * one row per extension, playthrough, key and game time, with a null value for
 * a deleted key. Saves and loads cut the rows after their point, like other
 * timeline tables. When the timeline archive (Version20261202090000) is
 * installed, the table gets its trigger, so a large rollback keeps the cut
 * rows in its branch.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261210131500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add per-NPC extension settings and the save-aware extension store';
    }

    /**
     * Adds core_extensions.npc_settings and creates core_extension_save_store with its archive trigger.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_extensions ADD COLUMN IF NOT EXISTS npc_settings JSONB NOT NULL DEFAULT '{}'");
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_extension_save_store ('
            . 'extension_id TEXT NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'store_key TEXT NOT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'value JSONB DEFAULT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (extension_id, playthrough_id, store_key, gamets)'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_extension_save_store_rewind ON core_extension_save_store (playthrough_id, gamets)'
        );
        $this->addSql(<<<'SQL'
            DO $do$
            BEGIN
                IF to_regprocedure(format('%I.core_timeline_archive_row()', current_schema())) IS NOT NULL
                    AND NOT EXISTS (SELECT 1 FROM pg_trigger t JOIN pg_class c ON c.oid = t.tgrelid
                        WHERE t.tgname = 'core_timeline_archive' AND c.relname = 'core_extension_save_store'
                        AND c.relnamespace = current_schema()::regnamespace) THEN
                    EXECUTE format(
                        'CREATE TRIGGER core_timeline_archive AFTER DELETE ON %I.core_extension_save_store REFERENCING OLD TABLE AS archived_rows '
                        || 'FOR EACH STATEMENT EXECUTE FUNCTION %I.core_timeline_archive_row()',
                        current_schema(), current_schema()
                    );
                END IF;
            END
            $do$
            SQL);
    }

    /**
     * Drops the table and the column again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_extension_save_store');
        $this->addSql('ALTER TABLE core_extensions DROP COLUMN IF EXISTS npc_settings');
    }
}
