<?php

/**
 * Renames plugin tables from plugin_<snake>_<name> to plugin_<snake>__<name>, the prefix "Delete data" now matches.
 *
 * With one underscore, the prefix of "shrine" also matched the tables of "shrine-blessings". Each id in
 * core_plugins or core_plugin_migrations is handled longest first, so a table already claimed by a longer id is
 * never claimed again by a shorter one. Only tables move; their indexes, sequences and any views keep their names,
 * which nothing looks up. A table whose new name would pass 63 bytes or is already taken keeps its name.
 * Running it again, or on a fresh install, changes nothing. down() renames the tables back.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270222090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Rename plugin tables to the plugin_<id>__ prefix';
    }

    /**
     * Gives every plugin table of a known id the double underscore. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            DO $$
            DECLARE
                known text[];
                snake text;
                item record;
                target text;
            BEGIN
                SELECT coalesce(array_agg(ids.snake ORDER BY char_length(ids.snake) DESC, ids.snake), '{}') INTO known FROM (
                    SELECT replace(id, '-', '_') AS snake FROM core_plugins
                    UNION SELECT replace(plugin_id, '-', '_') FROM core_plugin_migrations
                ) ids;
                FOREACH snake IN ARRAY known LOOP
                    FOR item IN SELECT c.relname FROM pg_class c WHERE c.relnamespace = current_schema()::regnamespace
                            AND c.relkind IN ('r', 'p') AND starts_with(c.relname, 'plugin_' || snake || '_')
                            AND NOT EXISTS (SELECT 1 FROM unnest(known) k WHERE starts_with(c.relname, 'plugin_' || k || '__')) LOOP
                        target := 'plugin_' || snake || '__' || substr(item.relname, char_length('plugin_' || snake || '_') + 1);
                        IF octet_length(target) > 63 OR to_regclass(quote_ident(target)) IS NOT NULL THEN
                            RAISE NOTICE 'Plugin table % keeps its name', item.relname;
                            CONTINUE;
                        END IF;
                        EXECUTE format('ALTER TABLE %I RENAME TO %I', item.relname, target);
                    END LOOP;
                END LOOP;
            END
            $$
            SQL);
    }

    /**
     * Gives the tables back their single underscore. Safe to run again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            DO $$
            DECLARE
                snake text;
                item record;
                target text;
            BEGIN
                FOR snake IN SELECT replace(id, '-', '_') FROM core_plugins
                        UNION SELECT replace(plugin_id, '-', '_') FROM core_plugin_migrations LOOP
                    FOR item IN SELECT c.relname FROM pg_class c WHERE c.relnamespace = current_schema()::regnamespace
                            AND c.relkind IN ('r', 'p') AND starts_with(c.relname, 'plugin_' || snake || '__') LOOP
                        target := 'plugin_' || snake || '_' || substr(item.relname, char_length('plugin_' || snake || '__') + 1);
                        IF to_regclass(quote_ident(target)) IS NULL THEN
                            EXECUTE format('ALTER TABLE %I RENAME TO %I', item.relname, target);
                        END IF;
                    END LOOP;
                END LOOP;
            END
            $$
            SQL);
    }
}
