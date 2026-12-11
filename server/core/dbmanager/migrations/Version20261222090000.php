<?php

/**
 * Renames the extension tables, columns and stored values to "plugin" (plugin API 2).
 *
 * In one transaction:
 * - the nine core_extension* tables become core_plugin*, with their indexes, checks, keys and sequence;
 * - every extension_id column becomes plugin_id, and core_npc.extensions_data becomes plugins_data;
 * - each plugin's own tables, views, sequences, indexes and functions named ext_<id>_* become plugin_<id>_*;
 * - the 'extension' source of Director moments, relationship checkpoint changes and plugin memories becomes 'plugin',
 *   and the input mode or event source 'extension_comment' becomes 'plugin_comment';
 * - queued hooks extension.* become plugin.*, and event types ext.<id>.<name> become plugin.<id>.<name> in the
 *   event history, trigger rules, settings, queued events, archived rows and NPC states;
 * - the NPC state key extensions_data becomes plugins_data in saved and runtime states, whose state_hash is
 *   recomputed as md5(state::text);
 * - archived rows (core_timeline_branch_row) take the new table names and keys, and Oghma provenance
 *   {"extension": id} becomes {"plugin": id}.
 * Running it again, or on a fresh install, changes nothing. down() renames everything back.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261222090000 extends AbstractMigration
{
    // NPC state tables whose jsonb state holds the per-plugin NPC data and whose state_hash is md5(state::text).
    private const STATE_TABLES = ['core_npc_history', 'core_npc_runtime_history', 'core_npc_runtime'];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Rename extension tables, columns and stored values to plugin (plugin API 2)';
    }

    /**
     * Renames extension to plugin. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->rename('extension', 'plugin', 'extensions_data', 'plugins_data', 'ext', 'plugin');
    }

    /**
     * Renames plugin back to extension. Safe to run again.
     */
    public function down(Schema $schema): void
    {
        $this->rename('plugin', 'extension', 'plugins_data', 'extensions_data', 'plugin', 'ext');
    }

    /**
     * Queues the statements of one direction: $from/$to name the word in core names and values, $fromData/$toData
     * the NPC data column and state key, and $fromPrefix/$toPrefix the own-table and event-type prefix.
     */
    private function rename(string $from, string $to, string $fromData, string $toData, string $fromPrefix, string $toPrefix): void
    {
        // Tables, then columns, then constraints, indexes and sequences: names only, data stays in place.
        $this->addSql(<<<SQL
            DO \$\$
            DECLARE
                item record;
                target text;
            BEGIN
                FOR item IN SELECT c.relname FROM pg_class c WHERE c.relnamespace = current_schema()::regnamespace
                        AND c.relkind IN ('r', 'p') AND c.relname LIKE 'core\\_{$from}%' LOOP
                    target := replace(item.relname, 'core_{$from}', 'core_{$to}');
                    IF to_regclass(quote_ident(target)) IS NOT NULL THEN
                        RAISE EXCEPTION 'Both % and % exist', item.relname, target;
                    END IF;
                    EXECUTE format('ALTER TABLE %I RENAME TO %I', item.relname, target);
                END LOOP;
                FOR item IN SELECT table_name, column_name FROM information_schema.columns
                        WHERE table_schema = current_schema() AND column_name IN ('{$from}_id', '{$fromData}') LOOP
                    target := CASE item.column_name WHEN '{$from}_id' THEN '{$to}_id' ELSE '{$toData}' END;
                    IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = current_schema()
                            AND table_name = item.table_name AND column_name = target) THEN
                        RAISE EXCEPTION 'Both %.% and %.% exist', item.table_name, item.column_name, item.table_name, target;
                    END IF;
                    EXECUTE format('ALTER TABLE %I RENAME COLUMN %I TO %I', item.table_name, item.column_name, target);
                END LOOP;
                FOR item IN SELECT con.conname, rel.relname FROM pg_constraint con JOIN pg_class rel ON rel.oid = con.conrelid
                        WHERE con.connamespace = current_schema()::regnamespace AND con.conname LIKE 'core\_{$from}%' LOOP
                    EXECUTE format('ALTER TABLE %I RENAME CONSTRAINT %I TO %I', item.relname, item.conname,
                        replace(item.conname, '{$from}', '{$to}'));
                END LOOP;
                FOR item IN SELECT c.relname, c.relkind FROM pg_class c WHERE c.relnamespace = current_schema()::regnamespace
                        AND c.relkind IN ('i', 'S') AND c.relname LIKE 'core\\_{$from}%' LOOP
                    EXECUTE format(CASE item.relkind WHEN 'i' THEN 'ALTER INDEX %I RENAME TO %I' ELSE 'ALTER SEQUENCE %I RENAME TO %I' END,
                        item.relname, replace(item.relname, 'core_{$from}', 'core_{$to}'));
                END LOOP;
            END
            \$\$
            SQL);

        // Each plugin's own objects: <prefix>_<id>_*. Tables first, so their indexes and sequences follow by name.
        $this->addSql(<<<SQL
            DO \$\$
            DECLARE
                item record;
            BEGIN
                FOR item IN SELECT c.relname, c.relkind FROM pg_class c WHERE c.relnamespace = current_schema()::regnamespace
                        AND c.relkind IN ('r', 'p', 'v', 'm', 'S', 'i') AND c.relname LIKE '{$fromPrefix}\\_%'
                        ORDER BY CASE c.relkind WHEN 'r' THEN 0 WHEN 'p' THEN 0 WHEN 'v' THEN 1 WHEN 'm' THEN 1 ELSE 2 END, c.relname LOOP
                    EXECUTE format(CASE item.relkind
                            WHEN 'v' THEN 'ALTER VIEW %I RENAME TO %I'
                            WHEN 'm' THEN 'ALTER MATERIALIZED VIEW %I RENAME TO %I'
                            WHEN 'S' THEN 'ALTER SEQUENCE %I RENAME TO %I'
                            WHEN 'i' THEN 'ALTER INDEX %I RENAME TO %I'
                            ELSE 'ALTER TABLE %I RENAME TO %I' END,
                        item.relname, '{$toPrefix}_' || substr(item.relname, char_length('{$fromPrefix}_') + 1));
                END LOOP;
                FOR item IN SELECT p.oid::regprocedure AS signature, p.proname FROM pg_proc p
                        WHERE p.pronamespace = current_schema()::regnamespace AND p.proname LIKE '{$fromPrefix}\\_%' LOOP
                    EXECUTE format('ALTER FUNCTION %s RENAME TO %I', item.signature,
                        '{$toPrefix}_' || substr(item.proname, char_length('{$fromPrefix}_') + 1));
                END LOOP;
            END
            \$\$
            SQL);

        // Checks that name the 'extension' value: drop, rewrite the rows, then add them with the new value.
        $this->addSql('ALTER TABLE core_director_moment DROP CONSTRAINT IF EXISTS core_director_moment_source');
        $this->addSql("UPDATE core_director_moment SET source = '{$to}' WHERE source = '{$from}'");
        $this->addSql('ALTER TABLE core_director_moment ADD CONSTRAINT core_director_moment_source '
            . "CHECK (source IN ('rule', 'judgement', '{$to}'))");
        $this->addSql('ALTER TABLE core_relationship_checkpoint_change DROP CONSTRAINT IF EXISTS core_relationship_checkpoint_change_source_check');
        $this->addSql("UPDATE core_relationship_checkpoint_change SET source = '{$to}' WHERE source = '{$from}'");
        $this->addSql('ALTER TABLE core_relationship_checkpoint_change ADD CONSTRAINT core_relationship_checkpoint_change_source_check '
            . "CHECK (source IN ('dialogue_evaluation', '{$to}'))");
        $this->addSql("UPDATE core_memory SET source_type = '{$to}' WHERE source_type = '{$from}'");
        // Lines a plugin asked for keep the input mode unprompted pacing and greetings count.
        $this->addSql("UPDATE core_dialogue_request SET input_mode = '{$to}_comment' WHERE input_mode = '{$from}_comment'");
        $this->addSql("UPDATE core_context_event SET payload = jsonb_set(payload, '{source}', '\"{$to}_comment\"') "
            . "WHERE payload ->> 'source' = '{$from}_comment'");

        // Hooks and event types stored as plain text.
        $this->addSql("UPDATE core_{$to}_events SET hook = '{$to}.' || substr(hook, char_length('{$from}.') + 1) WHERE hook LIKE '{$from}.%'");
        $eventType = "'^{$fromPrefix}\\.(?=[a-z0-9-]+\\.[a-z])'";
        $this->addSql("UPDATE core_context_event SET event_type = regexp_replace(event_type, {$eventType}, '{$toPrefix}.') WHERE event_type ~ {$eventType}");
        $this->addSql("UPDATE core_trigger_rule SET trigger_on = regexp_replace(trigger_on, {$eventType}, '{$toPrefix}.') WHERE trigger_on ~ {$eventType}");

        // JSON documents: a string that is exactly an event type, and the renamed keys.
        $jsonType = "'\"{$fromPrefix}\\.([a-z][a-z0-9]*(?:-[a-z0-9]+)*\\.[a-z][a-z0-9_]*)\"'";
        $retype = static fn (string $column): string => "regexp_replace({$column}::text, {$jsonType}, '\"{$toPrefix}.\\1\"', 'g')::jsonb";
        $typed = static fn (string $column): string => "{$column}::text ~ {$jsonType}";
        foreach (['core_config_setting' => 'config_value', 'core_npc' => 'metadata', 'core_profiles' => 'metadata', "core_{$to}_events" => 'payload'] as $table => $column) {
            $this->addSql("UPDATE {$table} SET {$column} = {$retype($column)} WHERE {$typed($column)}");
        }
        $this->addSql("UPDATE core_{$to}_request SET params = (params - '{$from}_id') || jsonb_build_object('{$to}_id', params -> '{$from}_id') "
            . "WHERE jsonb_typeof(params) = 'object' AND jsonb_exists(params, '{$from}_id')");
        foreach (['core_oghma_custom', 'core_oghma_update'] as $table) {
            $this->addSql("UPDATE {$table} SET provenance = (provenance - '{$from}') || jsonb_build_object('{$to}', provenance -> '{$from}') "
                . "WHERE jsonb_typeof(provenance) = 'object' AND jsonb_exists(provenance, '{$from}')");
        }
        // The state and its hash change together, so an unchanged NPC state keeps its hash.
        $keyed = "CASE WHEN jsonb_typeof(state) = 'object' AND jsonb_exists(state, '{$fromData}') "
            . "THEN (state - '{$fromData}') || jsonb_build_object('{$toData}', state -> '{$fromData}') ELSE state END";
        $state = $retype("({$keyed})");
        foreach (self::STATE_TABLES as $table) {
            $this->addSql("UPDATE {$table} SET state = {$state}, state_hash = md5(({$state})::text) "
                . "WHERE (jsonb_typeof(state) = 'object' AND jsonb_exists(state, '{$fromData}')) OR {$typed('state')}");
        }

        // Archived rows restore by table name and column keys, so they follow the live tables.
        $this->addSql("UPDATE core_timeline_branch_row SET table_name = 'core_{$to}' || substr(table_name, char_length('core_{$from}') + 1) "
            . "WHERE table_name LIKE 'core\\_{$from}%'");
        $this->addSql("UPDATE core_timeline_branch_row SET row_data = replace(replace(row_data::text, '\"{$from}_id\":', '\"{$to}_id\":'), "
            . "'\"{$fromData}\":', '\"{$toData}\":')::jsonb WHERE row_data::text LIKE '%\"{$from}_id\":%' OR row_data::text LIKE '%\"{$fromData}\":%'");
        $this->addSql("UPDATE core_timeline_branch_row SET row_data = {$retype('row_data')} WHERE {$typed('row_data')}");
        foreach (['core_memory' => 'source_type', 'core_director_moment' => 'source', 'core_relationship_checkpoint_change' => 'source'] as $table => $key) {
            $this->addSql("UPDATE core_timeline_branch_row SET row_data = jsonb_set(row_data, '{{$key}}', '\"{$to}\"') "
                . "WHERE table_name = '{$table}' AND row_data ->> '{$key}' = '{$from}'");
        }
    }
}
