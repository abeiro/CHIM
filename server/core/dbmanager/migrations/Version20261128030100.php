<?php

/**
 * Moves per-NPC Background Life goals into core_npc.background_life_goals.
 *
 * The donor kept that text in extended_data.background_life_goals. A whole
 * metadata or extended_data write would replace it, and a write of the text
 * would replace the rest of the document. The column is the copy Background
 * Life reads. up() copies a non-blank string from extended_data, or from
 * metadata when extended_data has none, and only when the column is null or
 * blank. A column that already holds text is kept. The key is then removed
 * from both documents, including when its value was empty or not a string, so
 * a later save of the document cannot put it back on top of the column.
 * Other keys are left as they are.
 *
 * Saved NPC copies in core_npc_history get the same move. A copy with no
 * such text gets an explicit JSON null: loading a state without the key
 * would keep the NPC's current goals, where the copy had none. Changed
 * copies have their state_hash recomputed. Version 20261128030000 is an
 * unrelated runtime migration; this one is the next unused version after it
 * and after Version20261128021900.
 *
 * down() puts a non-blank column value back into extended_data when that
 * key is absent, then drops the column. It does the same for saved copies
 * and removes the explicit nulls. It refuses when extended_data is not an
 * object, because the text would have nowhere to go without replacing that
 * value. A key already present is left as it is.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128030100 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Move NPC Background Life goals into core_npc.background_life_goals';
    }

    /**
     * Adds the column, copies legacy strings into it, and removes the legacy key.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc ADD COLUMN IF NOT EXISTS background_life_goals TEXT DEFAULT NULL');
        $this->addSql(
            'UPDATE core_npc SET '
            . 'background_life_goals = CASE '
            . "WHEN background_life_goals IS NOT NULL AND btrim(background_life_goals) <> '' THEN background_life_goals "
            . "WHEN jsonb_typeof(extended_data) = 'object' "
            . "AND jsonb_typeof(extended_data -> 'background_life_goals') = 'string' "
            . "AND btrim(extended_data ->> 'background_life_goals') <> '' "
            . "THEN extended_data ->> 'background_life_goals' "
            . "WHEN jsonb_typeof(metadata) = 'object' "
            . "AND jsonb_typeof(metadata -> 'background_life_goals') = 'string' "
            . "AND btrim(metadata ->> 'background_life_goals') <> '' "
            . "THEN metadata ->> 'background_life_goals' "
            . 'ELSE NULL END, '
            . 'extended_data = CASE WHEN jsonb_typeof(extended_data) = \'object\' '
            . "THEN extended_data - 'background_life_goals' ELSE extended_data END, "
            . 'metadata = CASE WHEN jsonb_typeof(metadata) = \'object\' '
            . "THEN metadata - 'background_life_goals' ELSE metadata END "
            . "WHERE (background_life_goals IS NOT NULL AND btrim(background_life_goals) = '') "
            . "OR (jsonb_typeof(extended_data) = 'object' AND jsonb_exists(extended_data, 'background_life_goals')) "
            . "OR (jsonb_typeof(metadata) = 'object' AND jsonb_exists(metadata, 'background_life_goals'))"
        );
        $this->addSql(
            'UPDATE core_npc_history AS h SET state = r.rewritten, state_hash = md5(r.rewritten::text) '
            . 'FROM ('
            . 'SELECT character_id, saved_gamets, jsonb_set('
            . 'CASE '
            . "WHEN jsonb_typeof(state -> 'metadata') = 'object' AND jsonb_typeof(state -> 'extended_data') = 'object' "
            . "THEN jsonb_set(jsonb_set(state, '{metadata}', (state -> 'metadata') - 'background_life_goals'), "
            . "'{extended_data}', (state -> 'extended_data') - 'background_life_goals') "
            . "WHEN jsonb_typeof(state -> 'metadata') = 'object' "
            . "THEN jsonb_set(state, '{metadata}', (state -> 'metadata') - 'background_life_goals') "
            . "WHEN jsonb_typeof(state -> 'extended_data') = 'object' "
            . "THEN jsonb_set(state, '{extended_data}', (state -> 'extended_data') - 'background_life_goals') "
            . 'ELSE state END, '
            . "'{background_life_goals}', CASE "
            . "WHEN jsonb_typeof(state -> 'background_life_goals') = 'string' "
            . "AND btrim(state ->> 'background_life_goals') <> '' THEN to_jsonb(state ->> 'background_life_goals') "
            . "WHEN jsonb_typeof(state -> 'extended_data') = 'object' "
            . "AND jsonb_typeof(state -> 'extended_data' -> 'background_life_goals') = 'string' "
            . "AND btrim(state -> 'extended_data' ->> 'background_life_goals') <> '' "
            . "THEN to_jsonb(state -> 'extended_data' ->> 'background_life_goals') "
            . "WHEN jsonb_typeof(state -> 'metadata') = 'object' "
            . "AND jsonb_typeof(state -> 'metadata' -> 'background_life_goals') = 'string' "
            . "AND btrim(state -> 'metadata' ->> 'background_life_goals') <> '' "
            . "THEN to_jsonb(state -> 'metadata' ->> 'background_life_goals') "
            . "ELSE 'null'::jsonb END) AS rewritten "
            . "FROM core_npc_history WHERE jsonb_typeof(state) = 'object') AS r "
            . 'WHERE h.character_id = r.character_id AND h.saved_gamets = r.saved_gamets '
            . 'AND h.state IS DISTINCT FROM r.rewritten'
        );
    }

    /**
     * Moves stored text back into extended_data when that key is free, then drops the column.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'DO $migration$ BEGIN '
            . 'IF EXISTS (SELECT 1 FROM information_schema.columns '
            . 'WHERE table_schema = current_schema() AND table_name = \'core_npc\' AND column_name = \'background_life_goals\') THEN '
            . 'IF EXISTS (SELECT 1 FROM core_npc WHERE background_life_goals IS NOT NULL AND btrim(background_life_goals) <> \'\' '
            . 'AND extended_data IS NOT NULL AND jsonb_typeof(extended_data) NOT IN (\'object\', \'null\')) THEN '
            . "RAISE EXCEPTION 'Version20261128030100 cannot move Background Life goals back: core_npc.extended_data is not an object.'; "
            . 'END IF; END IF; '
            . 'IF EXISTS (SELECT 1 FROM core_npc_history WHERE jsonb_typeof(state -> \'background_life_goals\') = \'string\' '
            . 'AND btrim(state ->> \'background_life_goals\') <> \'\' AND state -> \'extended_data\' IS NOT NULL '
            . 'AND jsonb_typeof(state -> \'extended_data\') IS DISTINCT FROM \'null\' '
            . 'AND jsonb_typeof(state -> \'extended_data\') <> \'object\') THEN '
            . "RAISE EXCEPTION 'Version20261128030100 cannot move a saved Background Life goal back: its extended_data is not an object.'; "
            . 'END IF; END $migration$'
        );
        $this->addSql(
            'UPDATE core_npc_history AS h SET state = r.rewritten, state_hash = md5(r.rewritten::text) '
            . 'FROM ('
            . 'SELECT character_id, saved_gamets, CASE '
            . "WHEN jsonb_typeof(state -> 'background_life_goals') = 'string' "
            . "AND btrim(state ->> 'background_life_goals') <> '' "
            . "AND (state -> 'extended_data' IS NULL OR jsonb_typeof(state -> 'extended_data') = 'null' "
            . "OR (jsonb_typeof(state -> 'extended_data') = 'object' "
            . "AND NOT jsonb_exists(state -> 'extended_data', 'background_life_goals'))) "
            . "THEN jsonb_set(state - 'background_life_goals', '{extended_data}', CASE "
            . "WHEN jsonb_typeof(state -> 'extended_data') = 'object' "
            . "THEN (state -> 'extended_data') || jsonb_build_object('background_life_goals', state ->> 'background_life_goals') "
            . "ELSE jsonb_build_object('background_life_goals', state ->> 'background_life_goals') END) "
            . "WHEN jsonb_typeof(state) = 'object' THEN state - 'background_life_goals' "
            . 'ELSE state END AS rewritten FROM core_npc_history) AS r '
            . 'WHERE h.character_id = r.character_id AND h.saved_gamets = r.saved_gamets '
            . 'AND h.state IS DISTINCT FROM r.rewritten'
        );
        $this->addSql(
            'DO $migration$ BEGIN '
            . 'IF EXISTS (SELECT 1 FROM information_schema.columns '
            . 'WHERE table_schema = current_schema() AND table_name = \'core_npc\' AND column_name = \'background_life_goals\') THEN '
            . 'UPDATE core_npc SET extended_data = CASE '
            . "WHEN background_life_goals IS NULL OR btrim(background_life_goals) = '' THEN extended_data "
            . "WHEN extended_data IS NULL OR jsonb_typeof(extended_data) = 'null' "
            . "THEN jsonb_build_object('background_life_goals', background_life_goals) "
            . "WHEN jsonb_typeof(extended_data) = 'object' AND NOT jsonb_exists(extended_data, 'background_life_goals') "
            . "THEN extended_data || jsonb_build_object('background_life_goals', background_life_goals) "
            . 'ELSE extended_data END '
            . "WHERE background_life_goals IS NOT NULL AND btrim(background_life_goals) <> ''; "
            . 'ALTER TABLE core_npc DROP COLUMN background_life_goals; '
            . 'END IF; END $migration$'
        );
    }
}
