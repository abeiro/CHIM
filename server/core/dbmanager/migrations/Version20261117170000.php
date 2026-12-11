<?php

/**
 * Creates the Background Life tables: position samples of BGL NPCs and the BGL log.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261117170000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_bgl_position and core_bgl_history for Background Life';
    }

    /**
     * Creates both tables with the checks a mapping cannot express.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE public.core_bgl_position ('
            . 'id BIGSERIAL PRIMARY KEY, playthrough_id UUID NOT NULL, character_id INT NOT NULL, gamets BIGINT NOT NULL, '
            . "source TEXT NOT NULL CHECK (source IN ('package', 'request', 'rpc', 'predicted')), "
            . 'loaded BOOLEAN NOT NULL DEFAULT FALSE, interior BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'worldspace_plugin TEXT NULL, worldspace_baseid TEXT NULL, cell_plugin TEXT NULL, cell_baseid TEXT NULL, '
            . 'x DOUBLE PRECISION NOT NULL, y DOUBLE PRECISION NOT NULL, z DOUBLE PRECISION NOT NULL, '
            . 'reported_location_plugin TEXT NULL, reported_location_baseid TEXT NULL, package JSONB NULL, '
            . 'location_id BIGINT NULL, map_worldspace_id BIGINT NULL, map_x DOUBLE PRECISION NULL, map_y DOUBLE PRECISION NULL, '
            . "confidence TEXT NOT NULL DEFAULT 'none' CHECK (confidence IN ('reported', 'near', 'none')), "
            . 'flag TEXT NULL, created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)');
        $this->addSql('CREATE INDEX core_bgl_position_npc_idx ON public.core_bgl_position (playthrough_id, character_id, gamets)');

        $this->addSql('CREATE TABLE public.core_bgl_history ('
            . 'id BIGSERIAL PRIMARY KEY, playthrough_id UUID NOT NULL, character_id INT NOT NULL, gamets BIGINT NOT NULL, '
            . "action TEXT NOT NULL, args JSONB NOT NULL DEFAULT '{}', reason TEXT NULL, "
            . "status TEXT NOT NULL CHECK (status IN ('proposed', 'rejected', 'executed', 'failed')), "
            . 'rejection_reason TEXT NULL, llm_request_id BIGINT NULL, created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)');
        $this->addSql('CREATE INDEX core_bgl_history_npc_idx ON public.core_bgl_history (playthrough_id, character_id, gamets)');
    }

    /**
     * Drops both tables; their rows are only BGL observations and log entries.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_bgl_history');
        $this->addSql('DROP TABLE public.core_bgl_position');
    }
}
