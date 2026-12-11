<?php

/**
 * Adds the authored player speech style to core_playthrough.
 *
 * Every existing playthrough keeps its row, background and background
 * revision, and starts with an empty style. The text is TEXT with a 1400
 * character check, like the background, so trailing spaces are kept as
 * written. The style shares the background revision, so no revision column
 * is added. Running up() again changes nothing: the column and the check are
 * skipped when they already exist. down() refuses while any style is not
 * empty; otherwise it drops only the style column and its check, and the
 * background columns stay.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125113000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_playthrough.player_speech_style (at most 1400 characters, empty by default)';
    }

    /**
     * Adds the style column and its length check, skipping either when it already exists.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "ALTER TABLE public.core_playthrough ADD COLUMN IF NOT EXISTS player_speech_style TEXT NOT NULL DEFAULT ''"
        );
        $this->addSql(
            "DO $$ BEGIN "
            . "IF NOT EXISTS (SELECT 1 FROM pg_constraint "
            . "WHERE conrelid = 'public.core_playthrough'::regclass "
            . "AND conname = 'core_playthrough_speech_style_length') THEN "
            . 'ALTER TABLE public.core_playthrough ADD CONSTRAINT core_playthrough_speech_style_length '
            . 'CHECK (char_length(player_speech_style) <= 1400); '
            . "END IF; "
            . "END $$"
        );
    }

    /**
     * Drops only the style check and column; the background, its revision and every row stay.
     *
     * Refuses while any playthrough holds a non-empty style, whitespace-only
     * included, because the text is kept as written and dropping it would lose
     * it. Clear the styles first. The ACCESS EXCLUSIVE lock, taken first in the
     * migration's transaction at the mode the drop needs, keeps a style from
     * being written between the check and the drop and never has to be
     * upgraded, so a writer holding ROW SHARE cannot deadlock it. Running
     * down() again once the column is gone changes nothing.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE public.core_playthrough IN ACCESS EXCLUSIVE MODE');
        $this->addSql(
            "DO $$ BEGIN "
            . "IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_playthrough' AND column_name = 'player_speech_style') THEN "
            . "IF EXISTS (SELECT 1 FROM public.core_playthrough WHERE player_speech_style <> '') THEN "
            . "RAISE EXCEPTION 'Player speech styles are stored; clear them before rolling back'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('ALTER TABLE public.core_playthrough DROP CONSTRAINT IF EXISTS core_playthrough_speech_style_length');
        $this->addSql('ALTER TABLE public.core_playthrough DROP COLUMN IF EXISTS player_speech_style');
    }
}
