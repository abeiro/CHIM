<?php

/**
 * Records who added each NPC script trigger, so the Automations page says whose run it is.
 *
 * core_npc_script_trigger gains added_by: 'assistant' for one the assistant added (npc_trigger add), 'player' for one
 * the player added from the page (a starter). A plugin's trigger keeps 'assistant' here; its plugin_id names its owner.
 * Existing triggers become 'assistant', as only the assistant and plugins added them before. Running it again changes
 * nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270219120000 extends AbstractMigration
{
    /** Names the change in server status. */
    public function getDescription(): string
    {
        return 'Record who added each NPC script trigger';
    }

    /** Adds the added_by column. */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_npc_script_trigger ADD COLUMN IF NOT EXISTS added_by TEXT NOT NULL DEFAULT 'assistant'");
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP CONSTRAINT IF EXISTS core_npc_script_trigger_added_by_check');
        $this->addSql("ALTER TABLE core_npc_script_trigger ADD CONSTRAINT core_npc_script_trigger_added_by_check CHECK (added_by IN ('assistant', 'player'))");
    }

    /** Drops the added_by column. */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP CONSTRAINT IF EXISTS core_npc_script_trigger_added_by_check');
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP COLUMN IF EXISTS added_by');
    }
}
