<?php

/**
 * Stores revision-checked overrides for code-owned chim Interact recipes.
 *
 * The highest migration already in this tree is Version20261128060000.
 * Version20261128050000 is the run and receipt tables. This one does not
 * alter those, and it does not reuse core_action_metadata: that table only
 * holds flat scalars and its action id cannot contain a colon.
 *
 * A missing row means the code recipe. NULL overrides are a reset, and the
 * row revision still advances, so a reset does not publish the code revision
 * again. Rollback drops the table only while it contains no rows. A stored
 * reset is a row, so it blocks rollback and the revision counter cannot restart.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128061000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_interact_composition for revision-checked chim recipe overrides';
    }

    /**
     * Creates the override table. A second run leaves an existing table in place.
     *
     * The override size matches InteractCompositions::MAX_OVERRIDE_BYTES.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_interact_composition ('
            . 'composition_id TEXT NOT NULL, '
            . 'revision BIGINT NOT NULL, '
            . 'based_on_code_rev INTEGER NOT NULL, '
            . 'overrides JSONB, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_interact_composition_pkey PRIMARY KEY (composition_id), '
            . "CONSTRAINT core_interact_composition_id CHECK (composition_id ~ '^[a-z][a-z0-9_]{0,16}:[a-z][a-z0-9_]{0,32}$'), "
            . 'CONSTRAINT core_interact_composition_revision CHECK (revision BETWEEN 1 AND 65535), '
            . 'CONSTRAINT core_interact_composition_base CHECK (based_on_code_rev BETWEEN 1 AND 32767), '
            . 'CONSTRAINT core_interact_composition_overrides CHECK ('
            . 'overrides IS NULL OR ('
            . "jsonb_typeof(overrides) = 'object' AND octet_length(overrides::text) <= 12000))"
            . ')'
        );
    }

    /**
     * Drops the table only while no recipe row is stored.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'DO $$ BEGIN '
            . "IF to_regclass('core_interact_composition') IS NOT NULL THEN "
            . 'LOCK TABLE core_interact_composition IN SHARE ROW EXCLUSIVE MODE; '
            . 'IF EXISTS (SELECT 1 FROM core_interact_composition) THEN '
            . "RAISE EXCEPTION 'interact composition revisions are stored and are not dropped by a rollback'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('DROP TABLE IF EXISTS core_interact_composition');
    }
}
