<?php

/**
 * Adds the authored player appearance to core_playthrough.
 *
 * Every existing playthrough keeps its row, background, speech style and
 * background revision, and starts with an empty appearance. The text is TEXT
 * with a 1400 character check, like the speech style, so trailing spaces are
 * kept as written. The appearance shares the background revision, so no
 * revision column is added. Running up() again changes nothing: the column
 * and the check are skipped when they already exist. down() refuses while any
 * appearance is not empty; otherwise it drops only the appearance column and
 * its check, and the background, speech style and revision columns stay.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125174500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_playthrough.player_appearance (at most 1400 characters, empty by default)';
    }

    /**
     * Adds the appearance column and its length check, skipping either when it already exists.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "ALTER TABLE public.core_playthrough ADD COLUMN IF NOT EXISTS player_appearance TEXT NOT NULL DEFAULT ''"
        );
        $this->addSql(
            "DO $$ BEGIN "
            . "IF NOT EXISTS (SELECT 1 FROM pg_constraint "
            . "WHERE conrelid = 'public.core_playthrough'::regclass "
            . "AND conname = 'core_playthrough_appearance_length') THEN "
            . 'ALTER TABLE public.core_playthrough ADD CONSTRAINT core_playthrough_appearance_length '
            . 'CHECK (char_length(player_appearance) <= 1400); '
            . "END IF; "
            . "END $$"
        );
    }

    /**
     * Drops only the appearance check and column; the background, speech style, revision and every row stay.
     *
     * Refuses while any playthrough holds a non-empty appearance, whitespace-only
     * included, because the text is kept as written and dropping it would lose
     * it. Clear the appearances first. The ACCESS EXCLUSIVE lock, taken first in
     * the migration's transaction at the mode the drop needs, keeps an
     * appearance from being written between the check and the drop and never
     * has to be upgraded, so a writer holding ROW SHARE cannot deadlock it.
     * Running down() again once the column is gone changes nothing.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE public.core_playthrough IN ACCESS EXCLUSIVE MODE');
        $this->addSql(
            "DO $$ BEGIN "
            . "IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_playthrough' AND column_name = 'player_appearance') THEN "
            . "IF EXISTS (SELECT 1 FROM public.core_playthrough WHERE player_appearance <> '') THEN "
            . "RAISE EXCEPTION 'Player appearances are stored; clear them before rolling back'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('ALTER TABLE public.core_playthrough DROP CONSTRAINT IF EXISTS core_playthrough_appearance_length');
        $this->addSql('ALTER TABLE public.core_playthrough DROP COLUMN IF EXISTS player_appearance');
    }
}
