<?php

/**
 * Records the checkpoint a new candidate was issued from and whether it reached the client.
 *
 * The column is not part of the saved payload. Existing rows stay null, and
 * nothing here invents a parent for them. Once lineage is stored it cannot be
 * dropped without losing the history visible from an issued checkpoint.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128030500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_relationship_checkpoint.parent_token for newly issued checkpoints';
    }

    /**
     * Adds a nullable parent. A second run leaves an existing column in place.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_relationship_checkpoint ADD COLUMN IF NOT EXISTS parent_token UUID DEFAULT NULL');
        $this->addSql('ALTER TABLE core_relationship_checkpoint ADD COLUMN IF NOT EXISTS history_exposed BOOLEAN NOT NULL DEFAULT FALSE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = 'core_relationship_checkpoint_parent_distinct' "
            . "AND conrelid = 'core_relationship_checkpoint'::regclass) THEN "
            . 'ALTER TABLE core_relationship_checkpoint ADD CONSTRAINT core_relationship_checkpoint_parent_distinct '
            . 'CHECK (parent_token IS NULL OR parent_token <> token); '
            . 'END IF; END $$'
        );
    }

    /** Drops the parent column only before any issued checkpoint uses it. */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'DO $$ BEGIN '
            . 'LOCK TABLE core_relationship_checkpoint IN SHARE ROW EXCLUSIVE MODE; '
            . 'IF EXISTS (SELECT 1 FROM core_relationship_checkpoint WHERE parent_token IS NOT NULL OR history_exposed) THEN '
            . "RAISE EXCEPTION 'relationship checkpoint lineage is stored and is not dropped by a rollback'; "
            . 'END IF; END $$'
        );
        $this->addSql('ALTER TABLE core_relationship_checkpoint DROP CONSTRAINT IF EXISTS core_relationship_checkpoint_parent_distinct');
        $this->addSql('ALTER TABLE core_relationship_checkpoint DROP COLUMN IF EXISTS parent_token');
        $this->addSql('ALTER TABLE core_relationship_checkpoint DROP COLUMN IF EXISTS history_exposed');
    }
}
