<?php

/** Keep evidence of a follow-up on the later episode so save rollback removes its effect. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231170000 extends AbstractMigration {
    /** Describe the optional link in the updater. */
    public function getDescription(): string {
        return 'Link witnessed follow-ups to earlier NPC memories';
    }

    /** Existing memories need no backfill. Only linked episodes enter the lookup index. */
    public function up(Schema $schema): void {
        $this->addSql('ALTER TABLE core_memory ADD COLUMN reinforces_id BIGINT REFERENCES core_memory(id) ON DELETE SET NULL');
        $this->addSql('CREATE INDEX core_memory_followup_idx ON core_memory (reinforces_id) WHERE reinforces_id IS NOT NULL');
    }

    /** Reverting removes the links and keeps both memories. */
    public function down(Schema $schema): void {
        $this->addSql('ALTER TABLE core_memory DROP COLUMN reinforces_id');
    }
}
