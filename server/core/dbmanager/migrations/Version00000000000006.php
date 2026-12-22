<?php

/** Retire unused assistant proposals, audit details and location anchors without discarding stored values. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version00000000000006 extends AbstractMigration
{
    /** Describe the cleanup in the database status list. */
    public function getDescription(): string
    {
        return 'Remove unused assistant proposal storage, audit fields and location anchors';
    }

    /** Check the old fields under the same locks as the schema changes. */
    public function up(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_assistant_proposal, core_assistant_audit, core_location IN ACCESS EXCLUSIVE MODE');
        $this->addSql(<<<'SQL'
            DO $cleanup$
            BEGIN
                IF EXISTS (SELECT FROM core_assistant_proposal) THEN
                    RAISE EXCEPTION 'Archive existing assistant proposals before removing core_assistant_proposal';
                END IF;
                IF EXISTS (SELECT FROM core_assistant_audit
                    WHERE proposal_id IS NOT NULL OR plan_hash IS NOT NULL OR receipt IS NOT NULL) THEN
                    RAISE EXCEPTION 'Archive populated proposal_id, plan_hash or receipt fields in core_assistant_audit first';
                END IF;
                IF EXISTS (SELECT FROM core_location WHERE anchor_plugin IS NOT NULL OR anchor_baseid IS NOT NULL) THEN
                    RAISE EXCEPTION 'Review existing core_location anchor references before removing them';
                END IF;
            END
            $cleanup$
            SQL);
        $this->addSql('DROP TABLE core_assistant_proposal');
        $this->addSql('ALTER TABLE core_assistant_audit DROP COLUMN proposal_id, DROP COLUMN plan_hash, DROP COLUMN receipt');
        $this->addSql('ALTER TABLE core_location DROP COLUMN anchor_plugin, DROP COLUMN anchor_baseid');
    }

    /** Restore the matching snapshot and previous code together. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException();
    }
}
