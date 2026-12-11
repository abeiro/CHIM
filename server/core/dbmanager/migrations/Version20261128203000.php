<?php

/** Stores one in-flight destination task per active playthrough for reconnect recovery. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128203000 extends AbstractMigration
{
    /** Identifies the journal in deployment reports. */
    public function getDescription(): string
    {
        return 'Keep pending NPC destination task operations across reconnects';
    }

    /** Stores live authority outside save snapshots. */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE core_npc_task_destination_run ('
            . 'playthrough_id UUID PRIMARY KEY REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'session_id UUID NOT NULL, run JSONB NOT NULL)'
        );
    }

    /** Drops only in-flight authority. Authored tasks and saved progress remain. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_npc_task_destination_run');
    }
}
