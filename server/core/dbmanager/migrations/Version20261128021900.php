<?php

/**
 * Adds the explicit-removal revision and the authored signals of a directed relationship.
 *
 * removed_at_revision stays null for every ordinary authored row, including a
 * historical row whose affinity is 0 or whose only text is private notes.
 * An explicit removal sets it to the row's current revision and requires the
 * six authored fields to be the defaults, both baseline markers to be that
 * same revision, and signals to be the empty authored object. The row and its
 * revision remain, so a later edit cannot reuse revision 0. Existing rows are
 * left active.
 *
 * signals is a separate jsonb object: last, best, worst, best_delta and
 * worst_delta. It is not relation detail, custom info or private notes, and
 * it is not filled from gameplay checkpoints. Existing rows get the empty object.
 *
 * Version20261105220000 records the table as first created. Re-applying that
 * migration after this column exists fails its shape check; this migration is
 * the upgrade. up() adds the column and the check only when they are missing.
 * down() refuses while any removal is stored, because dropping the column
 * would make those rows look like ordinary zero rows.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128021900 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Keep an explicit relationship removal and authored signals on the pair';
    }

    /**
     * Adds the nullable removal revision, the signals object, and the checks for both.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_relationship_config ADD COLUMN IF NOT EXISTS removed_at_revision BIGINT DEFAULT NULL');
        $this->addSql(
            'ALTER TABLE core_relationship_config ADD COLUMN IF NOT EXISTS signals JSONB NOT NULL '
            . 'DEFAULT \'{"last":"","best":"","worst":"","best_delta":null,"worst_delta":null}\'::jsonb'
        );
        $empty = '\'{"last":"","best":"","worst":"","best_delta":null,"worst_delta":null}\'::jsonb';
        $this->addSql(
            'DO $migration$ BEGIN '
            . 'IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = \'core_relationship_config_signals\' '
            . 'AND conrelid = \'core_relationship_config\'::regclass) THEN '
            . 'ALTER TABLE core_relationship_config ADD CONSTRAINT core_relationship_config_signals CHECK ('
            . 'signals IS NOT NULL AND jsonb_typeof(signals::jsonb) = \'object\' '
            . 'AND jsonb_exists(signals::jsonb, \'last\') AND jsonb_exists(signals::jsonb, \'best\') '
            . 'AND jsonb_exists(signals::jsonb, \'worst\') AND jsonb_exists(signals::jsonb, \'best_delta\') '
            . 'AND jsonb_exists(signals::jsonb, \'worst_delta\') '
            . 'AND ((signals::jsonb) - \'last\' - \'best\' - \'worst\' - \'best_delta\' - \'worst_delta\') = \'{}\'::jsonb '
            . 'AND jsonb_typeof((signals::jsonb)->\'last\') = \'string\' AND char_length((signals::jsonb)->>\'last\') <= 240 '
            . 'AND jsonb_typeof((signals::jsonb)->\'best\') = \'string\' AND char_length((signals::jsonb)->>\'best\') <= 240 '
            . 'AND jsonb_typeof((signals::jsonb)->\'worst\') = \'string\' AND char_length((signals::jsonb)->>\'worst\') <= 240 '
            . 'AND ((signals::jsonb)->\'best_delta\' = \'null\'::jsonb OR (jsonb_typeof((signals::jsonb)->\'best_delta\') = \'number\' '
            . 'AND ((signals::jsonb)->>\'best_delta\') ~ \'^-?(0|[1-9][0-9]{0,2})$\' '
            . 'AND ((signals::jsonb)->>\'best_delta\')::integer BETWEEN -100 AND 100)) '
            . 'AND ((signals::jsonb)->\'worst_delta\' = \'null\'::jsonb OR (jsonb_typeof((signals::jsonb)->\'worst_delta\') = \'number\' '
            . 'AND ((signals::jsonb)->>\'worst_delta\') ~ \'^-?(0|[1-9][0-9]{0,2})$\' '
            . 'AND ((signals::jsonb)->>\'worst_delta\')::integer BETWEEN -100 AND 100))); '
            . 'END IF; END $migration$'
        );
        $this->addSql(
            'DO $migration$ BEGIN '
            . 'IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = \'core_relationship_config_removed\' '
            . 'AND conrelid = \'core_relationship_config\'::regclass) THEN '
            . 'ALTER TABLE core_relationship_config ADD CONSTRAINT core_relationship_config_removed CHECK ('
            . 'removed_at_revision IS NULL OR (removed_at_revision = revision AND relation_detail = \'\' '
            . 'AND custom_info = \'\' AND private_notes = \'\' AND automatic_updates_locked = false '
            . 'AND baseline_affinity = 0 AND baseline_type = \'neutral\' '
            . 'AND affinity_baseline_revision = revision AND type_baseline_revision = revision '
            . "AND signals::jsonb = {$empty})); "
            . 'END IF; END $migration$'
        );
    }

    /**
     * Drops the removal column only when no explicit removal is stored.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'DO $migration$ BEGIN '
            . 'IF EXISTS (SELECT 1 FROM core_relationship_config WHERE removed_at_revision IS NOT NULL) THEN '
            . "RAISE EXCEPTION 'Version20261128021900 cannot be reverted while an explicit relationship removal is stored.'; "
            . 'END IF; '
            . 'ALTER TABLE core_relationship_config DROP CONSTRAINT IF EXISTS core_relationship_config_removed; '
            . 'ALTER TABLE core_relationship_config DROP CONSTRAINT IF EXISTS core_relationship_config_signals; '
            . 'ALTER TABLE core_relationship_config DROP COLUMN IF EXISTS removed_at_revision; '
            . 'ALTER TABLE core_relationship_config DROP COLUMN IF EXISTS signals; '
            . 'END $migration$'
        );
    }
}
