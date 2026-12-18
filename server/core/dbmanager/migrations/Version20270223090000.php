<?php

/**
 * Gives every plugin its own schema, plugin_<snake id>, and sets up the limited role chim_plugins its SQL runs as.
 *
 * 1. When this database account may, it creates the NOLOGIN role chim_plugins, joins it, and lets it read the
 *    tables of the core schema, now and later (default privileges). An account without those rights skips this
 *    step with a notice; plugins then keep the account's own rights and Server Plugins says so.
 * 2. For each id in core_plugins or core_plugin_migrations it creates the schema and moves the tables, views and
 *    standalone sequences named plugin_<snake>__<name> (Version20270222090000) into it as <name>. Indexes and
 *    sequences of a table move with it. A name already taken in the schema keeps its old name there.
 * 3. When the role is usable, each plugin schema and what the account owns in it goes to the role.
 *
 * Running it again, or on a fresh install, changes nothing. down() moves the objects back and drops empty plugin
 * schemas; the role stays.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270223090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Move plugin tables into one schema per plugin and set up the chim_plugins role';
    }

    /**
     * Sets up the role when allowed, moves the prefixed plugin objects into their schemas and hands those to the role.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            DO $$
            DECLARE
                core_schema text := current_schema();
                role_usable boolean := false;
                snake text;
                target text;
                item record;
            BEGIN
                IF to_regrole('chim_plugins') IS NULL THEN
                    BEGIN
                        CREATE ROLE chim_plugins NOLOGIN;
                    EXCEPTION WHEN insufficient_privilege OR duplicate_object THEN
                        RAISE NOTICE 'Could not create role chim_plugins: %', SQLERRM;
                    END;
                END IF;
                IF to_regrole('chim_plugins') IS NOT NULL THEN
                    BEGIN
                        GRANT chim_plugins TO CURRENT_USER;
                    EXCEPTION WHEN insufficient_privilege OR invalid_grant_operation THEN
                        RAISE NOTICE 'Could not join role chim_plugins: %', SQLERRM;
                    END;
                    role_usable := pg_has_role(current_user, 'chim_plugins',
                        CASE WHEN current_setting('server_version_num')::int >= 160000 THEN 'SET' ELSE 'MEMBER' END);
                END IF;
                IF role_usable THEN
                    EXECUTE format('GRANT USAGE ON SCHEMA %I TO chim_plugins', core_schema);
                    EXECUTE format('GRANT SELECT ON ALL TABLES IN SCHEMA %I TO chim_plugins', core_schema);
                    EXECUTE format('ALTER DEFAULT PRIVILEGES IN SCHEMA %I GRANT SELECT ON TABLES TO chim_plugins', core_schema);
                ELSE
                    RAISE NOTICE 'Plugin SQL keeps the rights of %; Server Plugins shows how to set up chim_plugins.', current_user;
                END IF;

                FOR snake IN SELECT DISTINCT ids.snake FROM (
                        SELECT replace(id, '-', '_') AS snake FROM core_plugins
                        UNION SELECT replace(plugin_id, '-', '_') FROM core_plugin_migrations
                    ) ids WHERE ids.snake ~ '^[a-z][a-z0-9_]*$' AND octet_length('plugin_' || ids.snake) <= 63 LOOP
                    target := 'plugin_' || snake;
                    IF to_regnamespace(target) IS NULL THEN
                        IF role_usable THEN
                            EXECUTE format('CREATE SCHEMA %I AUTHORIZATION chim_plugins', target);
                        ELSE
                            EXECUTE format('CREATE SCHEMA %I', target);
                        END IF;
                    END IF;
                    -- Tables first, so their sequences move with them; then views and the sequences left.
                    FOR item IN SELECT c.relname, c.relkind FROM pg_class c
                            WHERE c.relnamespace = core_schema::regnamespace AND starts_with(c.relname, target || '__')
                            AND c.relkind IN ('r', 'p', 'f', 'v', 'm', 'S')
                            ORDER BY CASE WHEN c.relkind IN ('r', 'p', 'f') THEN 0 WHEN c.relkind = 'S' THEN 2 ELSE 1 END, c.relname LOOP
                        IF to_regclass(format('%I.%I', core_schema, item.relname)) IS NULL THEN
                            CONTINUE;
                        END IF;
                        EXECUTE format('ALTER %s %I.%I SET SCHEMA %I', CASE item.relkind WHEN 'v' THEN 'VIEW'
                            WHEN 'm' THEN 'MATERIALIZED VIEW' WHEN 'S' THEN 'SEQUENCE' WHEN 'f' THEN 'FOREIGN TABLE' ELSE 'TABLE' END,
                            core_schema, item.relname, target);
                        IF to_regclass(format('%I.%I', target, substr(item.relname, char_length(target) + 3))) IS NULL THEN
                            EXECUTE format('ALTER %s %I.%I RENAME TO %I', CASE item.relkind WHEN 'v' THEN 'VIEW'
                                WHEN 'm' THEN 'MATERIALIZED VIEW' WHEN 'S' THEN 'SEQUENCE' WHEN 'f' THEN 'FOREIGN TABLE' ELSE 'TABLE' END,
                                target, item.relname, substr(item.relname, char_length(target) + 3));
                        ELSE
                            RAISE NOTICE 'Plugin object %.% keeps its name', target, item.relname;
                        END IF;
                    END LOOP;
                    IF role_usable THEN
                        EXECUTE format('ALTER SCHEMA %I OWNER TO chim_plugins', target);
                        FOR item IN SELECT c.relname, c.relkind FROM pg_class c
                                WHERE c.relnamespace = target::regnamespace AND c.relowner = current_user::regrole
                                AND c.relkind IN ('r', 'p', 'f', 'v', 'm', 'S')
                                AND NOT (c.relkind = 'S' AND EXISTS (SELECT 1 FROM pg_depend d WHERE d.classid = 'pg_class'::regclass
                                    AND d.objid = c.oid AND d.deptype IN ('a', 'i'))) LOOP
                            EXECUTE format('ALTER %s %I.%I OWNER TO chim_plugins', CASE item.relkind WHEN 'v' THEN 'VIEW'
                                WHEN 'm' THEN 'MATERIALIZED VIEW' WHEN 'S' THEN 'SEQUENCE' WHEN 'f' THEN 'FOREIGN TABLE' ELSE 'TABLE' END,
                                target, item.relname);
                        END LOOP;
                    END IF;
                END LOOP;
            END
            $$
            SQL);
    }

    /**
     * Moves the objects of each plugin schema back to the core schema as plugin_<snake>__<name> and drops empty schemas.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            DO $$
            DECLARE
                core_schema text := current_schema();
                snake text;
                source text;
                kind text;
                item record;
            BEGIN
                FOR snake IN SELECT DISTINCT ids.snake FROM (
                        SELECT replace(id, '-', '_') AS snake FROM core_plugins
                        UNION SELECT replace(plugin_id, '-', '_') FROM core_plugin_migrations
                    ) ids WHERE to_regnamespace('plugin_' || ids.snake) IS NOT NULL AND ids.snake ~ '^[a-z][a-z0-9_]*$' LOOP
                    source := 'plugin_' || snake;
                    FOR item IN SELECT c.relname, c.relkind FROM pg_class c WHERE c.relnamespace = source::regnamespace
                            AND c.relkind IN ('r', 'p', 'f', 'v', 'm', 'S')
                            AND NOT (c.relkind = 'S' AND EXISTS (SELECT 1 FROM pg_depend d WHERE d.classid = 'pg_class'::regclass
                                AND d.objid = c.oid AND d.deptype IN ('a', 'i')))
                            ORDER BY CASE WHEN c.relkind IN ('r', 'p', 'f') THEN 0 WHEN c.relkind = 'S' THEN 2 ELSE 1 END, c.relname LOOP
                        IF to_regclass(format('%I.%I', core_schema, source || '__' || item.relname)) IS NOT NULL
                                OR octet_length(source || '__' || item.relname) > 63 THEN
                            CONTINUE;
                        END IF;
                        kind := CASE item.relkind WHEN 'v' THEN 'VIEW' WHEN 'm' THEN 'MATERIALIZED VIEW' WHEN 'S' THEN 'SEQUENCE'
                            WHEN 'f' THEN 'FOREIGN TABLE' ELSE 'TABLE' END;
                        EXECUTE format('ALTER %s %I.%I RENAME TO %I', kind, source, item.relname, source || '__' || item.relname);
                        EXECUTE format('ALTER %s %I.%I SET SCHEMA %I', kind, source, source || '__' || item.relname, core_schema);
                    END LOOP;
                    IF NOT EXISTS (SELECT 1 FROM pg_class c WHERE c.relnamespace = source::regnamespace) THEN
                        EXECUTE format('DROP SCHEMA %I', source);
                    END IF;
                END LOOP;
            END
            $$
            SQL);
    }
}
