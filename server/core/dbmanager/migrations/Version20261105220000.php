<?php

/**
 * Creates core_relationship_config, the relationship an author configures for one directed character pair in one playthrough.
 *
 * The key is (playthrough_id, source_character_id, target_character_id).
 * There are deliberately no foreign keys, so loading an older save or
 * deleting an NPC neither removes these rows nor is blocked by them. Checks
 * keep the texts within 512/4096/4096 characters (char_length, so Unicode
 * code points), the affinity within -100..100, the type in its stored form,
 * the characters different, the revision at least 1 and each baseline marker
 * between 0 and the revision. Texts are TEXT, so trailing spaces are kept as
 * written.
 *
 * up() creates the table when it is missing, then compares the table's
 * columns, defaults, constraints and indexes with a temporary table built
 * from the same definition, and fails when they differ instead of accepting
 * a table of another shape. Running it again on the table it created
 * changes nothing. down() refuses to run, because dropping the table would
 * delete what authors wrote.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105220000 extends AbstractMigration
{
    // The table definition, used for the real table and for the temporary one it is compared with.
    private const DEFINITION = 'playthrough_id UUID NOT NULL, '
        . 'source_character_id INT NOT NULL, '
        . 'target_character_id INT NOT NULL, '
        . "relation_detail TEXT DEFAULT '' NOT NULL, "
        . "custom_info TEXT DEFAULT '' NOT NULL, "
        . "private_notes TEXT DEFAULT '' NOT NULL, "
        . 'automatic_updates_locked BOOLEAN DEFAULT false NOT NULL, '
        . 'baseline_affinity INT DEFAULT 0 NOT NULL, '
        . "baseline_type TEXT DEFAULT 'neutral' NOT NULL, "
        . 'revision BIGINT NOT NULL, '
        . 'affinity_baseline_revision BIGINT DEFAULT 0 NOT NULL, '
        . 'type_baseline_revision BIGINT DEFAULT 0 NOT NULL, '
        . 'created_at TIMESTAMP(0) WITHOUT TIME ZONE NOT NULL, '
        . 'updated_at TIMESTAMP(0) WITHOUT TIME ZONE NOT NULL, '
        . 'CONSTRAINT core_relationship_config_pkey PRIMARY KEY (playthrough_id, source_character_id, target_character_id), '
        . 'CONSTRAINT core_relationship_config_characters CHECK '
        . '(source_character_id > 0 AND target_character_id > 0 AND source_character_id <> target_character_id), '
        . 'CONSTRAINT core_relationship_config_text_length CHECK '
        . '(char_length(relation_detail) <= 512 AND char_length(custom_info) <= 4096 AND char_length(private_notes) <= 4096), '
        . 'CONSTRAINT core_relationship_config_affinity CHECK (baseline_affinity BETWEEN -100 AND 100), '
        . "CONSTRAINT core_relationship_config_type CHECK (baseline_type ~ '^[a-z][a-z0-9_-]{0,49}$'), "
        . 'CONSTRAINT core_relationship_config_revisions CHECK (revision >= 1 '
        . 'AND affinity_baseline_revision BETWEEN 0 AND revision AND type_baseline_revision BETWEEN 0 AND revision)';

    /**
     * Creates the table when it is missing, and refuses to go on when an existing one has another shape.
     *
     * Columns are compared with their type, nullability and default;
     * constraints by their definition (NOT NULL is already part of the
     * column); indexes by their definition with the table name left out.
     */
    public function up(Schema $schema): void
    {
        $definition = self::DEFINITION;
        $this->addSql(
            'DO $migration$ DECLARE differences INTEGER; BEGIN '
            . "IF to_regclass('public.core_relationship_config') IS NULL THEN "
            . "CREATE TABLE public.core_relationship_config ({$definition}); "
            . 'END IF; '
            . "CREATE TEMPORARY TABLE core_relationship_config_expected ({$definition}); "
            . 'WITH shape AS ('
            . "SELECT a.attrelid AS rel, 'column' AS kind, a.attname::text AS name, "
            . "format_type(a.atttypid, a.atttypmod) || CASE WHEN a.attnotnull THEN ' NOT NULL' ELSE '' END "
            . "|| coalesce(' DEFAULT ' || pg_get_expr(d.adbin, d.adrelid), '') AS definition "
            . 'FROM pg_attribute a LEFT JOIN pg_attrdef d ON d.adrelid = a.attrelid AND d.adnum = a.attnum '
            . 'WHERE a.attnum > 0 AND NOT a.attisdropped '
            . "UNION ALL SELECT c.conrelid, 'constraint', c.conname::text, pg_get_constraintdef(c.oid) "
            . "FROM pg_constraint c WHERE c.contype <> 'n' "
            . "UNION ALL SELECT i.indrelid, 'index', '', "
            . "regexp_replace(pg_get_indexdef(i.indexrelid), ' ON \\S+ USING ', ' ON table USING ') "
            . 'FROM pg_index i), '
            . "actual AS (SELECT kind, name, definition FROM shape WHERE rel = 'public.core_relationship_config'::regclass), "
            . "expected AS (SELECT kind, name, definition FROM shape WHERE rel = 'pg_temp.core_relationship_config_expected'::regclass) "
            . 'SELECT count(*) INTO differences FROM ('
            . '(SELECT * FROM actual EXCEPT SELECT * FROM expected) '
            . 'UNION ALL (SELECT * FROM expected EXCEPT SELECT * FROM actual)) d; '
            . 'DROP TABLE pg_temp.core_relationship_config_expected; '
            . 'IF differences > 0 THEN '
            . "RAISE EXCEPTION 'public.core_relationship_config already exists with another shape "
            . "(% differing columns, constraints or indexes); it was left unchanged', differences; "
            . 'END IF; '
            . 'END $migration$'
        );
    }

    /**
     * Refuses to run: dropping the table would delete the relationships authors configured.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Version20261105220000 cannot be reverted: dropping core_relationship_config '
            . 'would delete the relationship configuration authors wrote.'
        );
    }
}
