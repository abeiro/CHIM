<?php

/** Lets core_npc_plan hold NPC scripts too: an assistant-written program run by the same npc-plan worker. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261216230000 extends AbstractMigration
{
    /** Names the change in server status. */
    public function getDescription(): string
    {
        return 'Keep NPC scripts (assistant-written programs for one or more NPCs) beside NPC plans';
    }

    /**
     * A script row has kind 'script', its program, threads, variables, checkpoints, the NPCs it claims (actors) and the
     * instructions it ran; character_id is null for it. Existing plans keep kind 'plan' and every value they had. The one
     * active plan per NPC rule now holds for plans only; a GIN index finds the active script claiming an NPC.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_npc_plan ADD COLUMN IF NOT EXISTS kind TEXT NOT NULL DEFAULT 'plan' CHECK (kind IN ('plan', 'script'))");
        $this->addSql('ALTER TABLE core_npc_plan ADD COLUMN IF NOT EXISTS name TEXT');
        $this->addSql('ALTER TABLE core_npc_plan ADD COLUMN IF NOT EXISTS program JSONB');
        $this->addSql('ALTER TABLE core_npc_plan ADD COLUMN IF NOT EXISTS threads JSONB');
        $this->addSql('ALTER TABLE core_npc_plan ADD COLUMN IF NOT EXISTS vars JSONB');
        $this->addSql('ALTER TABLE core_npc_plan ADD COLUMN IF NOT EXISTS checkpoints JSONB');
        $this->addSql("ALTER TABLE core_npc_plan ADD COLUMN IF NOT EXISTS actors BIGINT[] NOT NULL DEFAULT '{}'");
        $this->addSql('ALTER TABLE core_npc_plan ADD COLUMN IF NOT EXISTS executed INTEGER NOT NULL DEFAULT 0');
        $this->addSql('ALTER TABLE core_npc_plan ALTER COLUMN character_id DROP NOT NULL');
        $this->addSql('DROP INDEX IF EXISTS core_npc_plan_one_active');
        $this->addSql(
            "CREATE UNIQUE INDEX IF NOT EXISTS core_npc_plan_one_active_plan ON core_npc_plan (playthrough_id, character_id) "
            . "WHERE status = 'active' AND kind = 'plan'"
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_plan_actors ON core_npc_plan USING GIN (actors)');
    }

    /** Removes the script rows and columns and restores the plan-only index. */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_npc_plan WHERE kind = 'script'");
        $this->addSql('DROP INDEX IF EXISTS core_npc_plan_actors');
        $this->addSql('DROP INDEX IF EXISTS core_npc_plan_one_active_plan');
        $this->addSql(
            "CREATE UNIQUE INDEX IF NOT EXISTS core_npc_plan_one_active ON core_npc_plan (playthrough_id, character_id) WHERE status = 'active'"
        );
        $this->addSql('ALTER TABLE core_npc_plan ALTER COLUMN character_id SET NOT NULL');
        foreach (['executed', 'actors', 'checkpoints', 'vars', 'threads', 'program', 'name', 'kind'] as $column) {
            $this->addSql("ALTER TABLE core_npc_plan DROP COLUMN IF EXISTS {$column}");
        }
    }
}
