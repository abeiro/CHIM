<?php

/**
 * Adds the book tables: the texts of books, notes and letters, and each time the player read one.
 *
 * core_book is shared by every playthrough and holds each text once, by
 * (source, source_key). core_book_read belongs to a playthrough and keeps
 * the game time of every read, so loading an earlier save can delete the
 * reads after it. Deleting a book deletes its reads.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105090000 extends AbstractMigration
{
    /**
     * Creates core_book and core_book_read with their indexes.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_book ('
            . 'id BIGSERIAL NOT NULL, source TEXT NOT NULL, source_key TEXT NOT NULL, '
            . 'plugin TEXT DEFAULT NULL, base_id TEXT DEFAULT NULL, kind TEXT NOT NULL, '
            . 'title TEXT NOT NULL, content TEXT NOT NULL, '
            . "metadata JSONB NOT NULL DEFAULT '{}', "
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (id)'
            . ')'
        );
        $this->addSql('CREATE UNIQUE INDEX core_book_source_idx ON public.core_book (source, source_key)');
        $this->addSql('CREATE INDEX core_book_title_idx ON public.core_book (title)');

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

    /**
     * Drops both tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_book_read');
        $this->addSql('DROP TABLE public.core_book');
    }
}
