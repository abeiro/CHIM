<?php

/** Keep independent schedule operations for different actors in the same load. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231190000 extends AbstractMigration {
    /** Retain existing in-flight tokens when upgrading from the single-slot journal. */
    public function up(Schema $schema): void {
        $this->addSql("ALTER TABLE core_npc_schedule_execution DROP CONSTRAINT core_npc_schedule_execution_pkey,
            ADD COLUMN character_id INTEGER GENERATED ALWAYS AS
            (COALESCE((execution->'occurrence'->>'character_id')::integer, 0)) STORED");
        $this->addSql('ALTER TABLE core_npc_schedule_execution ADD PRIMARY KEY (playthrough_id, character_id)');
    }

    /** Refuse a downgrade while several operations are live instead of discarding their tokens. */
    public function down(Schema $schema): void {
        $this->addSql('ALTER TABLE core_npc_schedule_execution DROP CONSTRAINT core_npc_schedule_execution_pkey,
            DROP COLUMN character_id, ADD PRIMARY KEY (playthrough_id)');
    }
}
