<?php

/**
 * Drops core_book_read: each book read is now a read_book player.action context event.
 *
 * Context events already follow the save timeline and reach the dialogue
 * context, so a table of their own only repeated them. core_book stays.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105110000 extends AbstractMigration
{
    /**
     * Drops core_book_read and its reads.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_book_read');
    }

    /**
     * Creates core_book_read again, empty, as Version20261105090000 made it.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_book_read ('
            . 'id BIGSERIAL NOT NULL, '
            . 'book_id BIGINT NOT NULL REFERENCES public.core_book (id) ON DELETE CASCADE, '
            . 'playthrough_id UUID NOT NULL, gamets BIGINT NOT NULL, gametm BIGINT NOT NULL, '
            . 'read_from TEXT NOT NULL, '
            . 'recorded_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (id)'
            . ')'
        );
        $this->addSql('CREATE INDEX core_book_read_time_idx ON public.core_book_read (playthrough_id, gamets, gametm)');
        $this->addSql('CREATE INDEX core_book_read_book_idx ON public.core_book_read (book_id, playthrough_id)');
    }
}
