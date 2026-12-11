<?php

/**
 * Leases one auto-greeting attempt per playthrough, NPC and cooldown anchor.
 *
 * A leased row lasts 90 seconds of wall time and owns the queue request.
 * Played and interrupted rows stay on the timeline. Released rows do not
 * hold the anchor. Saves and loads cut rows after the restored game time
 * the same way they cut context events; a load also drops every lease.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128070000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Lease NPC auto-greeting attempts against a playthrough cooldown anchor';
    }

    /**
     * Creates the greeting ledger. Running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_greeting ('
            . 'greeting_id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'speaker_rid TEXT NOT NULL, '
            . 'anchor_key TEXT NOT NULL, '
            . 'anchor_gamets BIGINT NOT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'gametm BIGINT NOT NULL, '
            . 'request_id TEXT NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'chain_id UUID NOT NULL, '
            . 'status TEXT NOT NULL, '
            . 'leased_until TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT NOW(), '
            . 'CONSTRAINT core_npc_greeting_pkey PRIMARY KEY (greeting_id), '
            . 'CONSTRAINT core_npc_greeting_character CHECK (character_id >= 1), '
            . 'CONSTRAINT core_npc_greeting_anchor_gamets CHECK (anchor_gamets >= 0), '
            . 'CONSTRAINT core_npc_greeting_gamets CHECK (gamets >= 0), '
            . 'CONSTRAINT core_npc_greeting_gametm CHECK (gametm >= 0), '
            . "CONSTRAINT core_npc_greeting_status CHECK (status IN ('leased', 'played', 'interrupted', 'released')), "
            . 'CONSTRAINT core_npc_greeting_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_npc_greeting_character_fk FOREIGN KEY (character_id) '
            . 'REFERENCES core_npc (character_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_npc_greeting_live_anchor '
            . 'ON core_npc_greeting (playthrough_id, character_id, anchor_key) '
            . "WHERE status IN ('leased', 'played', 'interrupted')"
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_npc_greeting_actor_idx '
            . 'ON core_npc_greeting (playthrough_id, character_id, gamets DESC, gametm DESC)'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_npc_greeting_request_idx ON core_npc_greeting (request_id)'
        );
    }

    /**
     * Removes the greeting ledger.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_npc_greeting');
    }
}
