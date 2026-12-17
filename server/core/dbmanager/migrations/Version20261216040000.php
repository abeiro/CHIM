<?php

/** Stores NPC plans: the assistant's multi-step errands for one NPC, advanced by the npc-plan worker. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261216040000 extends AbstractMigration
{
    /** Names the table in server status. */
    public function getDescription(): string
    {
        return 'Keep NPC plans (multi-step NPC errands) per playthrough';
    }

    /** One row per plan, its steps and their progress in one JSON list. At most one active plan per NPC and playthrough. */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_plan ('
            . 'plan_id UUID PRIMARY KEY, '
            . 'playthrough_id UUID NOT NULL REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'character_id BIGINT NOT NULL, '
            . "status TEXT NOT NULL CHECK (status IN ('active', 'completed', 'failed', 'cancelled', 'rewound')), "
            . 'cursor INTEGER NOT NULL DEFAULT 0, '
            . 'steps JSONB NOT NULL, '
            . 'session_id UUID, '
            . 'created_gamets BIGINT NOT NULL, '
            . 'origin TEXT NOT NULL, '
            . 'reason TEXT, '
            // The game task a step still holds ({kind, token, session_id}), written before it is sent, cleared once let go.
            . 'release JSONB, '
            . 'revision INTEGER NOT NULL DEFAULT 1, '
            . 'created_at TIMESTAMPTZ NOT NULL DEFAULT now(), '
            . 'updated_at TIMESTAMPTZ NOT NULL DEFAULT now())'
        );
        $this->addSql(
            "CREATE UNIQUE INDEX IF NOT EXISTS core_npc_plan_one_active ON core_npc_plan (playthrough_id, character_id) WHERE status = 'active'"
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_plan_playthrough ON core_npc_plan (playthrough_id, created_at)');
    }

    /** Drops the plans. Nothing else depends on them. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_npc_plan');
    }
}
