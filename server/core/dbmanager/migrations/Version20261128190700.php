<?php

/** Stores the one native schedule operation being reconciled for a playthrough. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128190700 extends AbstractMigration
{
    /** Gives operators a searchable description in the migration list. */
    public function getDescription(): string
    {
        return 'Keep pending NPC schedule operations across worker restarts';
    }

    /** Live operation authority is kept separately from saved schedule outcomes. */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE core_npc_schedule_execution ('
            . 'playthrough_id UUID PRIMARY KEY REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'session_id UUID NOT NULL, execution JSONB NOT NULL)'
        );
    }

    /** Removes the execution journal without changing authored schedules. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_npc_schedule_execution');
    }
}
