<?php

/**
 * Adds core_context_event, the game events recorded for dialogue context.
 *
 * Events are read by playthrough in game-time order (gamets, then gametm), so
 * the main indexes follow that order. A partial index finds the events whose
 * references are still waiting to be resolved.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261028170000 extends AbstractMigration
{
    /**
     * Creates the event table and its indexes.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_context_event ('
            . 'id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'event_type TEXT NOT NULL, '
            . 'gamets BIGINT NOT NULL CHECK (gamets >= 0), '
            . 'gametm BIGINT NOT NULL CHECK (gametm >= 0), '
            . 'recorded_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'dialogue_status TEXT DEFAULT NULL, '
            . "characters_present JSONB NOT NULL DEFAULT '[]', "
            . 'location_id BIGINT DEFAULT NULL, '
            . "party JSONB NOT NULL DEFAULT '[]', "
            . "payload JSONB NOT NULL DEFAULT '{}', "
            . "context_metadata JSONB NOT NULL DEFAULT '{}', "
            . 'request_id TEXT DEFAULT NULL, '
            . 'utterance_id TEXT DEFAULT NULL, '
            . 'chain_id TEXT DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (id)'
            . ')'
        );
        $this->addSql('CREATE INDEX core_context_event_time_idx ON public.core_context_event (playthrough_id, gamets, gametm)');
        $this->addSql(
            'CREATE INDEX core_context_event_type_idx ON public.core_context_event (playthrough_id, event_type, gamets, gametm)'
        );
        $this->addSql(
            'CREATE INDEX core_context_event_status_idx ON public.core_context_event (playthrough_id, dialogue_status, gamets, gametm)'
        );
        $this->addSql('CREATE INDEX core_context_event_request_idx ON public.core_context_event (request_id)');
        $this->addSql('CREATE INDEX core_context_event_utterance_idx ON public.core_context_event (utterance_id)');
        $this->addSql('CREATE INDEX core_context_event_chain_idx ON public.core_context_event (chain_id)');
        $this->addSql(
            'CREATE INDEX core_context_event_unresolved_idx ON public.core_context_event (id) '
            . "WHERE context_metadata -> 'unresolved_references' IS NOT NULL"
        );
    }

    /**
     * Removes the event table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_context_event');
    }
}
