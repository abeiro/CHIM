<?php

/**
 * Lets NPC script triggers fire on any context event type and on core happenings (plugin API 2.1).
 *
 * The event check of core_npc_script_trigger gains event, memory, diary, relationship and script_finished.
 * core_npc_trigger_happening is the small queue CoreEvents writes a happening to while a trigger of its kind is
 * active; the npc-plan worker's trigger pass reads it with a cursor on its ids and deletes rows older than an hour.
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270217120000 extends AbstractMigration
{
    /** Names the change in server status. */
    public function getDescription(): string
    {
        return 'Let NPC script triggers fire on context events and core happenings';
    }

    /** Widens the event check and creates the happening queue. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP CONSTRAINT IF EXISTS core_npc_script_trigger_event_check');
        $this->addSql('ALTER TABLE core_npc_script_trigger ADD CONSTRAINT core_npc_script_trigger_event_check CHECK (event IN '
            . "('enter', 'time', 'combat_start', 'combat_end', 'sees', 'dialogue', 'event', 'memory', 'diary', 'relationship', 'script_finished'))");
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_trigger_happening ('
            . 'id BIGSERIAL PRIMARY KEY, '
            . 'playthrough_id UUID NOT NULL REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'event TEXT NOT NULL, '
            . "payload JSONB NOT NULL DEFAULT '{}', "
            . 'created_at TIMESTAMPTZ NOT NULL DEFAULT now())'
        );
    }

    /** Drops the queue and the new triggers, and restores the old check. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_npc_trigger_happening');
        $this->addSql("DELETE FROM core_npc_script_trigger WHERE event IN ('event', 'memory', 'diary', 'relationship', 'script_finished')");
        $this->addSql('ALTER TABLE core_npc_script_trigger DROP CONSTRAINT IF EXISTS core_npc_script_trigger_event_check');
        $this->addSql('ALTER TABLE core_npc_script_trigger ADD CONSTRAINT core_npc_script_trigger_event_check CHECK (event IN '
            . "('enter', 'time', 'combat_start', 'combat_end', 'sees', 'dialogue'))");
    }
}
