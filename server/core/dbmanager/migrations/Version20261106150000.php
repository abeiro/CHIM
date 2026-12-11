<?php

/**
 * Makes core_npc.goals structured JSONB and creates core_npc_biography_import and core_npc_custom.
 *
 * goals becomes JSONB. Text stored before is kept byte for byte as a JSON
 * string: it is never split into goals or given a status. Saves taken
 * before keep their text goals; loading one restores it as the same JSON
 * string, which NpcProfileValues shows as it was. A goals column that is
 * already JSONB is left as it is, so the step runs again harmlessly.
 *
 * core_npc_biography_import holds one row per NPC that received a factory
 * biography (see AbstractNpcBiographyImport): character_id is the key and a
 * foreign key to core_npc that deletes the row with its NPC, npc_name is
 * unique. core_npc_custom holds the Custom text an author wrote for an NPC
 * (see AbstractNpcCustom), at most one row per character_id, with the same
 * cascading foreign key; a row exists only while the text is not blank.
 * Neither table is part of core_npc, so saves and loads never touch them.
 * As in Version20261105220000, an existing table is compared with a
 * temporary one built from the same definition, and the migration fails
 * instead of accepting a table of another shape. down() refuses to run,
 * because dropping the record would let a later import refill fields that
 * authors cleared, and dropping Custom would lose authored text.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261106150000 extends AbstractMigration
{
    // Each table's definition, used for the real table and for the temporary one it is compared with.
    private const IMPORT_DEFINITION = 'character_id INT NOT NULL, '
        . 'npc_name VARCHAR(128) NOT NULL, '
        . 'plugin VARCHAR(255) NOT NULL, '
        . 'refid VARCHAR(16) NOT NULL, '
        . 'base_plugin TEXT DEFAULT NULL, '
        . 'base_formid VARCHAR(16) DEFAULT NULL, '
        . 'catalog_digest VARCHAR(64) NOT NULL, '
        . 'filled JSONB NOT NULL, '
        . 'kept JSONB NOT NULL, '
        . 'imported_at TIMESTAMP(0) WITHOUT TIME ZONE NOT NULL, '
        . 'CONSTRAINT core_npc_biography_import_pkey PRIMARY KEY (character_id), '
        . 'CONSTRAINT core_npc_biography_import_npc_name_key UNIQUE (npc_name), '
        . "CONSTRAINT core_npc_biography_import_digest CHECK (catalog_digest ~ '^[0-9a-f]{64}$'), "
        . "CONSTRAINT core_npc_biography_import_columns CHECK (jsonb_typeof(filled) = 'array' AND jsonb_typeof(kept) = 'array')";

    private const CUSTOM_DEFINITION = 'character_id INT NOT NULL, '
        . 'custom TEXT NOT NULL, '
        . 'CONSTRAINT core_npc_custom_pkey PRIMARY KEY (character_id), '
        . "CONSTRAINT core_npc_custom_text CHECK (btrim(custom) <> '' AND char_length(custom) <= 4000)";

    /**
     * Converts goals to JSONB once, then creates the import record and Custom tables or refuses ones of another shape.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'DO $migration$ BEGIN '
            . "IF (SELECT data_type FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_npc' AND column_name = 'goals') = 'text' THEN "
            . 'ALTER TABLE public.core_npc ALTER COLUMN goals TYPE JSONB USING to_jsonb(goals); '
            . 'END IF; '
            . 'END $migration$'
        );

        $this->addSql(self::ensureTable('core_npc_biography_import', self::IMPORT_DEFINITION));
        $this->addSql(self::ensureTable('core_npc_custom', self::CUSTOM_DEFINITION));
    }

    /**
     * Returns the SQL that creates a table with its foreign key to core_npc, or refuses an existing one of another shape.
     *
     * The foreign key is added to the real table only, because a temporary
     * table cannot reference a permanent one, and is checked on its own.
     */
    private static function ensureTable(string $table, string $definition): string
    {
        $foreignKey = "CONSTRAINT {$table}_character_fk FOREIGN KEY (character_id) "
            . 'REFERENCES public.core_npc (character_id) ON DELETE CASCADE';

        $relations = "('public.{$table}'::regclass, 'pg_temp.{$table}_expected'::regclass)";

        return 'DO $migration$ DECLARE differences INTEGER; BEGIN '
            . "IF to_regclass('public.{$table}') IS NULL THEN "
            . "CREATE TABLE public.{$table} ({$definition}, {$foreignKey}); "
            . 'END IF; '
            . "CREATE TEMPORARY TABLE {$table}_expected ({$definition}); "
            . 'WITH shape AS ('
            . "SELECT a.attrelid AS rel, 'column' AS kind, a.attname::text AS name, "
            . "format_type(a.atttypid, a.atttypmod) || CASE WHEN a.attnotnull THEN ' NOT NULL' ELSE '' END "
            . "|| coalesce(' DEFAULT ' || pg_get_expr(d.adbin, d.adrelid), '') AS definition "
            . 'FROM pg_attribute a LEFT JOIN pg_attrdef d ON d.adrelid = a.attrelid AND d.adnum = a.attnum '
            . "WHERE a.attrelid IN {$relations} AND a.attnum > 0 AND NOT a.attisdropped "
            . "UNION ALL SELECT c.conrelid, 'constraint', c.conname::text, pg_get_constraintdef(c.oid) "
            . "FROM pg_constraint c WHERE c.conrelid IN {$relations} AND c.contype NOT IN ('n', 'f') "
            . "UNION ALL SELECT i.indrelid, 'index', '', "
            . "regexp_replace(pg_get_indexdef(i.indexrelid), ' ON \\S+ USING ', ' ON table USING ') "
            . "FROM pg_index i WHERE i.indrelid IN {$relations}), "
            . "actual AS (SELECT kind, name, definition FROM shape WHERE rel = 'public.{$table}'::regclass), "
            . "expected AS (SELECT kind, name, definition FROM shape WHERE rel = 'pg_temp.{$table}_expected'::regclass) "
            . 'SELECT count(*) INTO differences FROM ('
            . '(SELECT * FROM actual EXCEPT SELECT * FROM expected) '
            . 'UNION ALL (SELECT * FROM expected EXCEPT SELECT * FROM actual)) d; '
            . "DROP TABLE pg_temp.{$table}_expected; "
            . "IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conrelid = 'public.{$table}'::regclass "
            . "AND conname = '{$table}_character_fk' AND contype = 'f' "
            . "AND pg_get_constraintdef(oid) = 'FOREIGN KEY (character_id) REFERENCES core_npc(character_id) ON DELETE CASCADE') THEN "
            . 'differences := differences + 1; '
            . 'END IF; '
            . 'IF differences > 0 THEN '
            . "RAISE EXCEPTION 'public.{$table} already exists with another shape "
            . "(% differing columns, constraints or indexes); it was left unchanged', differences; "
            . 'END IF; '
            . 'END $migration$';
    }

    /**
     * Refuses to run: dropping the import record would let a later import refill fields authors cleared.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Version20261106150000 cannot be reverted: dropping core_npc_biography_import would let a later '
            . 'biography import refill fields authors cleared, dropping core_npc_custom would lose authored text, '
            . 'and goals written as JSON have no text form.'
        );
    }
}
