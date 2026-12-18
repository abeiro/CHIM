<?php

/**
 * Keeps each NPC script trigger's recent firings for the Automations page.
 *
 * core_npc_script_trigger gains history: the last firings (newest first, at most NpcScriptTriggers::HISTORY_KEEP),
 * each with when it happened, whether it started its script or was skipped and why, and the script it started.
 * Existing triggers start with an empty history. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270218090000 extends AbstractMigration
{
    /** Names the change in server status. */
    public function getDescription(): string
    {
        return 'Keep the recent firings of NPC script triggers';
    }

    /** Adds the history column. */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_npc_script_trigger ADD COLUMN IF NOT EXISTS history JSONB NOT NULL DEFAULT '[]'");
    }

    /** Drops the history column. */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP COLUMN IF EXISTS history');
    }
}
