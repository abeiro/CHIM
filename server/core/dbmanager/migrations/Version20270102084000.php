<?php

/** Keep existing schedules daily until an author chooses an arrival rule. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270102084000 extends AbstractMigration {
    /** The same rule is saved with NPC-managed schedules in the JSON checkpoint. */
    public function up(Schema $schema): void {
        $this->addSql("ALTER TABLE core_npc_schedule ADD COLUMN recurrence VARCHAR(100) NOT NULL DEFAULT 'daily'");
    }

    /** Dropping the rule would turn one-time commitments into daily routines. */
    public function down(Schema $schema): void {
        $this->throwIrreversibleMigrationException();
    }
}
