<?php

/** Preserve the Skyrim date of the original bard performance. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231160000 extends AbstractMigration {
    /** Describe the schema change in the server updater. */
    public function getDescription(): string {
        return 'Record game time for new bard songs';
    }

    /** Older recordings have no reliable game timestamp. */
    public function up(Schema $schema): void {
        $this->addSql('ALTER TABLE core_bard_song ADD COLUMN IF NOT EXISTS gamets BIGINT DEFAULT NULL');
    }

    /** Keep recordings intact when reverting game dates. */
    public function down(Schema $schema): void {
        $this->addSql('ALTER TABLE core_bard_song DROP COLUMN IF EXISTS gamets');
    }
}
