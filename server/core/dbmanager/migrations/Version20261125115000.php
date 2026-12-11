<?php

/**
 * Adds the player background audience to core_playthrough.
 *
 * player_bio_known_by_all is a BOOLEAN, NOT NULL, FALSE (private) by
 * default, so new playthroughs start private. Only when the column is first
 * added, existing playthroughs whose background holds any non-whitespace
 * character are set to TRUE (known by all), which keeps the audience those
 * biographies had before; empty and whitespace-only backgrounds stay private.
 * The background text, its revision and its change time are not touched. The
 * audience shares the background revision, so no revision column is added.
 * Running up() again changes nothing: the column already exists, so the
 * backfill never runs over a choice made since.
 *
 * down() refuses, under a table lock in the same transaction, while any
 * playthrough holds an audience other than the one up() would derive from its
 * background, because that choice would be lost on the way back; otherwise it
 * drops only the audience column. The background columns and every row stay.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125115000 extends AbstractMigration
{
    // True for a background holding at least one non-whitespace character; the same test in up() and down().
    private const AUTHORED = "player_background ~ '[^[:space:]]'";

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_playthrough.player_bio_known_by_all (private by default; existing non-blank backgrounds known by all)';
    }

    /**
     * Adds the audience column and, only when it is new, marks existing non-blank backgrounds as known by all.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'DO $$ BEGIN '
            . "IF NOT EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_playthrough' AND column_name = 'player_bio_known_by_all') THEN "
            . 'ALTER TABLE public.core_playthrough ADD COLUMN player_bio_known_by_all BOOLEAN NOT NULL DEFAULT FALSE; '
            . 'UPDATE public.core_playthrough SET player_bio_known_by_all = TRUE WHERE ' . self::AUTHORED . '; '
            . 'END IF; END $$'
        );
    }

    /**
     * Drops only the audience column, refusing while a chosen audience differs from the one up() would restore.
     *
     * The ACCESS EXCLUSIVE lock, taken first at the mode the drop needs, keeps
     * an audience from being written between the check and the drop. Running
     * down() again once the column is gone changes nothing.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE public.core_playthrough IN ACCESS EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_playthrough' AND column_name = 'player_bio_known_by_all') THEN "
            . 'IF EXISTS (SELECT 1 FROM public.core_playthrough WHERE player_bio_known_by_all IS DISTINCT FROM (' . self::AUTHORED . ')) THEN '
            . "RAISE EXCEPTION 'Player background audiences were chosen; restore the derived audience before rolling back'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('ALTER TABLE public.core_playthrough DROP COLUMN IF EXISTS player_bio_known_by_all');
    }
}
