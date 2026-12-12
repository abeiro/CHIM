<?php

/** Retire unused rule storage without deleting authored rules or their history. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;
use Psr\Log\NullLogger;

final class Version20261231120000 extends AbstractMigration {
    /** Identify the storage change in migration reports. */
    public function getDescription(): string {
        return 'Remove empty trigger tables and detach automatic director moments';
    }

    /** Fresh installs and unused editors have no rule data to preserve. */
    public function up(Schema $schema): void {
        // Keep populated legacy tables and their links intact for rollback and playthrough deletion.
        $this->addSql(<<<'SQL'
            DO $$
            BEGIN
                LOCK TABLE core_trigger_rule, core_trigger_fire IN ACCESS EXCLUSIVE MODE;
                IF NOT EXISTS (SELECT FROM core_trigger_rule) AND NOT EXISTS (SELECT FROM core_trigger_fire) THEN
                    ALTER TABLE core_director_moment DROP COLUMN fire_id;
                    DROP TABLE core_trigger_fire, core_trigger_rule;
                END IF;
            END $$
            SQL);
    }

    /** Restore the original empty tables and link only where they were removed. */
    public function down(Schema $schema): void {
        // The original migration uses IF NOT EXISTS, so it leaves existing moments and rules alone.
        require_once __DIR__ . '/Version20261208230000.php';
        $original = new Version20261208230000($this->connection, new NullLogger());
        $original->up($schema);
        foreach ($original->getSql() as $query) {
            $this->addSql($query->getStatement());
        }
        $this->addSql('ALTER TABLE core_director_moment ADD COLUMN IF NOT EXISTS fire_id BIGINT '
            . 'CONSTRAINT core_director_moment_fire_fk REFERENCES core_trigger_fire (id) ON DELETE SET NULL');
    }
}
