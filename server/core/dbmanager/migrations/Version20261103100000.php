<?php

/**
 * Adds the long-term memory table and the table that slows down retries of failing background work.
 *
 * core_memory holds the memories every source produces (context windows,
 * diaries, inner thoughts, letters), each with the game time it belongs to,
 * so loading an earlier save can delete the ones after it. core_worker_unit
 * keeps a row only while a unit of background work keeps failing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261103100000 extends AbstractMigration
{
    /**
     * Creates core_memory and core_worker_unit with their indexes.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_memory ('
            . 'id BIGSERIAL NOT NULL, playthrough_id UUID NOT NULL, '
            . 'gamets BIGINT NOT NULL, gametm BIGINT NOT NULL, from_gamets BIGINT NOT NULL, '
            . 'source_type TEXT NOT NULL, source_key TEXT NOT NULL, '
            . 'source_id_from BIGINT DEFAULT NULL, source_id_to BIGINT DEFAULT NULL, '
            . 'episode INTEGER NOT NULL DEFAULT 1, owner_character_id INTEGER DEFAULT NULL, '
            . "character_ids JSONB NOT NULL DEFAULT '[]', location_id BIGINT DEFAULT NULL, "
            . "text TEXT NOT NULL, tags TEXT NOT NULL DEFAULT '', "
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (id)'
            . ')'
        );
        $this->addSql(
            'CREATE UNIQUE INDEX core_memory_source_idx ON public.core_memory '
            . '(playthrough_id, source_type, source_key, episode)'
        );
        $this->addSql('CREATE INDEX core_memory_time_idx ON public.core_memory (playthrough_id, gamets)');
        $this->addSql('CREATE INDEX core_memory_owner_idx ON public.core_memory (owner_character_id)');
        $this->addSql('CREATE INDEX core_memory_characters_idx ON public.core_memory USING GIN (character_ids)');

        $this->addSql(
            'CREATE TABLE public.core_worker_unit ('
            . 'worker TEXT NOT NULL, unit_key TEXT NOT NULL, failures INTEGER NOT NULL DEFAULT 0, '
            . 'last_error TEXT DEFAULT NULL, retry_after TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (worker, unit_key)'
            . ')'
        );
    }

    /**
     * Drops both tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_worker_unit');
        $this->addSql('DROP TABLE public.core_memory');
    }
}
