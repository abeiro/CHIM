<?php

/**
 * Stores the outgoing automatic-update lock for one source NPC in one playthrough.
 *
 * The row is separate from each directed pair's automatic_updates_locked flag.
 * No row means unlocked at revision 0. The first change inserts revision 1, and
 * every later change, including an unlock, advances the revision so an in-flight
 * evaluation captured earlier cannot publish. Pair rows, baselines and history
 * are not rewritten. down() refuses to drop a row an author has stored.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128030300 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create the per-source relationship automatic-update lock and its offer witness';
    }

    /**
     * Creates the scoped lock table and the revision column an unexposed offer remembers.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_relationship_source_lock ('
            . 'playthrough_id UUID NOT NULL, '
            . 'source_character_id INT NOT NULL, '
            . 'locked BOOLEAN NOT NULL, '
            . 'revision BIGINT NOT NULL, '
            . 'CONSTRAINT core_relationship_source_lock_pkey PRIMARY KEY (playthrough_id, source_character_id), '
            . 'CONSTRAINT core_relationship_source_lock_source CHECK (source_character_id > 0), '
            . 'CONSTRAINT core_relationship_source_lock_revision CHECK (revision >= 1)'
            . ')'
        );
        $this->addSql(
            'ALTER TABLE core_relationship_batch '
            . 'ADD COLUMN offered_source_lock_revision BIGINT DEFAULT NULL '
            . 'CONSTRAINT core_relationship_batch_source_lock_revision '
            . 'CHECK (offered_source_lock_revision IS NULL OR offered_source_lock_revision >= 0)'
        );
    }

    /**
     * Drops the lock table only while no source lock is stored, then drops the offer witness.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF to_regclass('core_relationship_source_lock') IS NOT NULL THEN "
            . 'LOCK TABLE core_relationship_source_lock IN SHARE ROW EXCLUSIVE MODE; '
            . 'IF EXISTS (SELECT 1 FROM core_relationship_source_lock) THEN '
            . "RAISE EXCEPTION 'relationship source locks are stored and are not dropped by a rollback'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('ALTER TABLE core_relationship_batch DROP COLUMN IF EXISTS offered_source_lock_revision');
        $this->addSql('DROP TABLE IF EXISTS core_relationship_source_lock');
    }
}
