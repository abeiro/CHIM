<?php

/** Keeps saved NPC scripts (named, with parameters, for every playthrough) and the triggers that start them in one playthrough. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261217010000 extends AbstractMigration
{
    /** Names the change in server status. */
    public function getDescription(): string
    {
        return 'Keep saved NPC scripts and the triggers that start them';
    }

    /**
     * core_npc_script_def holds one saved script: its name (unique without case), description, parameters and program as
     * the assistant wrote it. It belongs to no playthrough, so every save can run it.
     *
     * core_npc_script_trigger holds one trigger of a playthrough: the event it waits for and its filter, the saved script
     * and arguments it runs, once and cooldown, its own progress (state: event cursor, last clock reading or condition
     * watch) and what its last firing did. Deleting a saved script deletes its triggers.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_script_def ('
            . 'def_id UUID PRIMARY KEY, '
            . 'name TEXT NOT NULL, '
            . "description TEXT NOT NULL DEFAULT '', "
            . "params JSONB NOT NULL DEFAULT '[]', "
            . 'program JSONB NOT NULL, '
            . 'created_at TIMESTAMPTZ NOT NULL DEFAULT now(), '
            . 'updated_at TIMESTAMPTZ NOT NULL DEFAULT now())'
        );
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_npc_script_def_name ON core_npc_script_def (lower(name))');
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_script_trigger ('
            . 'trigger_id UUID PRIMARY KEY, '
            . 'playthrough_id UUID NOT NULL REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'def_id UUID NOT NULL REFERENCES core_npc_script_def (def_id) ON DELETE CASCADE, '
            . "event TEXT NOT NULL CHECK (event IN ('enter', 'time', 'combat_start', 'combat_end', 'sees', 'dialogue')), "
            . "filter JSONB NOT NULL DEFAULT '{}', "
            . "args JSONB NOT NULL DEFAULT '{}', "
            . 'once BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'cooldown_minutes INTEGER NOT NULL DEFAULT 0, '
            . "status TEXT NOT NULL DEFAULT 'active' CHECK (status IN ('active', 'spent')), "
            . "state JSONB NOT NULL DEFAULT '{}', "
            . 'fired INTEGER NOT NULL DEFAULT 0, '
            . 'last_fired_gamets BIGINT, '
            . 'last_result TEXT, '
            . 'created_at TIMESTAMPTZ NOT NULL DEFAULT now(), '
            . 'updated_at TIMESTAMPTZ NOT NULL DEFAULT now())'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_script_trigger_active ON core_npc_script_trigger (playthrough_id) WHERE status = \'active\'');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_script_trigger_def ON core_npc_script_trigger (def_id)');
    }

    /** Drops both tables. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_npc_script_trigger');
        $this->addSql('DROP TABLE IF EXISTS core_npc_script_def');
    }
}
