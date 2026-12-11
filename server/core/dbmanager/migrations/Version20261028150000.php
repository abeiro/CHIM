<?php

/**
 * Adds the tables that keep NPC data in step with the player's saves.
 *
 * core_playthrough records the active playthrough, core_save_point every save
 * received, and core_npc_history the NPC states at those saves. NPCs record
 * the in-game time they were created, so a load can remove later ones.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261028150000 extends AbstractMigration
{
    /**
     * Creates the playthrough, save point, and NPC history tables.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_playthrough ('
            . 'playthrough_id UUID NOT NULL, active BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'last_saved_gamets BIGINT DEFAULT NULL, last_loaded_gamets BIGINT DEFAULT NULL, '
            . 'created_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (playthrough_id)'
            . ')'
        );
        $this->addSql('CREATE UNIQUE INDEX core_playthrough_active_idx ON public.core_playthrough (active) WHERE active');

        $this->addSql(
            'CREATE TABLE public.core_save_point ('
            . 'playthrough_id UUID NOT NULL, gamets BIGINT NOT NULL, '
            . 'created_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (playthrough_id, gamets), '
            . 'CONSTRAINT core_save_point_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES public.core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE public.core_npc_history ('
            . 'character_id INTEGER NOT NULL, saved_gamets BIGINT NOT NULL, '
            . 'state_hash TEXT NOT NULL, state JSONB NOT NULL, '
            . 'PRIMARY KEY (character_id, saved_gamets), '
            . 'CONSTRAINT core_npc_history_npc_fk FOREIGN KEY (character_id) '
            . 'REFERENCES public.core_npc (character_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE INDEX core_npc_history_saved_idx ON public.core_npc_history (saved_gamets)');

        $this->addSql('ALTER TABLE public.core_npc ADD COLUMN created_gamets BIGINT DEFAULT NULL');
        $this->addSql('CREATE INDEX core_npc_created_gamets_idx ON public.core_npc (created_gamets)');
    }

    /**
     * Removes the tables and the NPC creation time.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX public.core_npc_created_gamets_idx');
        $this->addSql('ALTER TABLE public.core_npc DROP COLUMN created_gamets');
        $this->addSql('DROP TABLE public.core_npc_history');
        $this->addSql('DROP TABLE public.core_save_point');
        $this->addSql('DROP TABLE public.core_playthrough');
    }
}
