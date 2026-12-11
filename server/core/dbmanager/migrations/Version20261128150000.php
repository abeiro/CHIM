<?php

/**
 * Adds the stores of the dynamic profile: queued "Update profile now" requests and the copies kept for revert.
 *
 * core_npc_biography_request holds at most one queued request per NPC, for
 * the playthrough it was asked in. The worker deletes it when it publishes;
 * loads and playthrough switches discard every request.
 *
 * core_npc_dynamic_profile_history keeps, per playthrough and NPC, the
 * dynamic_biography document an update replaced, so the last update can be
 * reverted. updated_gamets is the game time of the update that replaced it.
 * The worker keeps the newest ten per NPC and playthrough; a save or load at
 * game time T deletes that playthrough's copies made after T, as the runtime
 * history does. Deleting the playthrough or the NPC removes its rows.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128150000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Queue dynamic profile refresh requests and keep dynamic profile copies per playthrough';
    }

    /**
     * Creates both tables. Running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_biography_request ('
            . 'character_id INTEGER NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'requested_at TIMESTAMP(0) WITH TIME ZONE DEFAULT NOW() NOT NULL, '
            . 'CONSTRAINT core_npc_biography_request_pkey PRIMARY KEY (character_id), '
            . 'CONSTRAINT core_npc_biography_request_npc_fk FOREIGN KEY (character_id) '
            . 'REFERENCES core_npc (character_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_npc_biography_request_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_dynamic_profile_history ('
            . 'copy_id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'updated_gamets BIGINT NOT NULL, '
            . 'state_hash TEXT NOT NULL, '
            . 'state JSONB NOT NULL, '
            . 'created_at TIMESTAMP(0) WITH TIME ZONE DEFAULT NOW() NOT NULL, '
            . 'CONSTRAINT core_npc_dynamic_profile_history_pkey PRIMARY KEY (copy_id), '
            . 'CONSTRAINT core_npc_dynamic_profile_history_gamets CHECK (updated_gamets >= 0), '
            . 'CONSTRAINT core_npc_dynamic_profile_history_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_npc_dynamic_profile_history_npc_fk FOREIGN KEY (character_id) '
            . 'REFERENCES core_npc (character_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_npc_dynamic_profile_history_npc_idx '
            . 'ON core_npc_dynamic_profile_history (playthrough_id, character_id, updated_gamets DESC, copy_id DESC)'
        );
    }

    /**
     * Removes both tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_npc_dynamic_profile_history');
        $this->addSql('DROP TABLE IF EXISTS core_npc_biography_request');
    }
}
