<?php

/**
 * Stores the signed significance of an automatic relationship sentence.
 *
 * The sentence itself stays in reason. Significance is not part of the history
 * response. Existing rows have neither. A reason and a significance are stored
 * together or not at all. down() refuses once either a significance or a reason
 * longer than the previous limit is stored.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128030600 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Store signed significance with an automatic relationship reason';
    }

    /**
     * Adds the nullable significance and lets a public reason use the proposal limit.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_relationship_change ADD COLUMN IF NOT EXISTS significance INT DEFAULT NULL');
        $this->addSql('ALTER TABLE core_relationship_change DROP CONSTRAINT IF EXISTS core_relationship_change_reason');
        $this->addSql(
            'ALTER TABLE core_relationship_change ADD CONSTRAINT core_relationship_change_reason '
            . 'CHECK (reason IS NULL OR char_length(reason) <= 240)'
        );
        $this->addSql('ALTER TABLE core_relationship_change DROP CONSTRAINT IF EXISTS core_relationship_change_significance');
        $this->addSql(
            'ALTER TABLE core_relationship_change ADD CONSTRAINT core_relationship_change_significance CHECK ('
            . '(reason IS NULL AND significance IS NULL) OR ('
            . 'reason IS NOT NULL AND significance IS NOT NULL '
            . 'AND significance BETWEEN -100 AND 100 AND significance <> 0))'
        );
    }

    /**
     * Removes the significance only before any automatic sentence uses it.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'DO $$ BEGIN '
            . "IF to_regclass('core_relationship_change') IS NOT NULL THEN "
            . 'LOCK TABLE core_relationship_change IN SHARE ROW EXCLUSIVE MODE; '
            . 'IF EXISTS (SELECT 1 FROM core_relationship_change WHERE significance IS NOT NULL OR char_length(reason) > 200) THEN '
            . "RAISE EXCEPTION 'automatic relationship significance is stored and is not dropped by a rollback'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('ALTER TABLE core_relationship_change DROP CONSTRAINT IF EXISTS core_relationship_change_significance');
        $this->addSql('ALTER TABLE core_relationship_change DROP COLUMN IF EXISTS significance');
        $this->addSql('ALTER TABLE core_relationship_change DROP CONSTRAINT IF EXISTS core_relationship_change_reason');
        $this->addSql(
            'ALTER TABLE core_relationship_change ADD CONSTRAINT core_relationship_change_reason '
            . 'CHECK (reason IS NULL OR char_length(reason) <= 200)'
        );
    }
}
