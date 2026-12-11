<?php

/**
 * Adds the authored player background, its revision and its last change time to core_playthrough.
 *
 * Every existing playthrough starts with an empty background, revision 0 and
 * no change time. The text is TEXT with a 4000 character check rather than
 * VARCHAR(4000), so trailing spaces are always kept as written. This version
 * sorts before Version20261105210000, so a database that already ran that one
 * runs this one afterwards; it only alters core_playthrough, so the order does
 * not matter. Running up() again changes nothing: columns and checks that
 * already exist are skipped. down() refuses to run, because dropping the
 * columns would delete text the player wrote.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105200000 extends AbstractMigration
{
    /**
     * Adds the three background columns and their checks, skipping any that already exist.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_playthrough '
            . "ADD COLUMN IF NOT EXISTS player_background TEXT NOT NULL DEFAULT '', "
            . 'ADD COLUMN IF NOT EXISTS background_revision BIGINT NOT NULL DEFAULT 0, '
            . 'ADD COLUMN IF NOT EXISTS background_updated_at TIMESTAMP(0) WITHOUT TIME ZONE DEFAULT NULL'
        );
        $this->addSql(
            "DO $$ BEGIN "
            . "IF NOT EXISTS (SELECT 1 FROM pg_constraint "
            . "WHERE conrelid = 'public.core_playthrough'::regclass "
            . "AND conname = 'core_playthrough_background_length') THEN "
            . 'ALTER TABLE public.core_playthrough ADD CONSTRAINT core_playthrough_background_length '
            . 'CHECK (char_length(player_background) <= 4000); '
            . "END IF; "
            . "IF NOT EXISTS (SELECT 1 FROM pg_constraint "
            . "WHERE conrelid = 'public.core_playthrough'::regclass "
            . "AND conname = 'core_playthrough_background_revision') THEN "
            . 'ALTER TABLE public.core_playthrough ADD CONSTRAINT core_playthrough_background_revision '
            . 'CHECK (background_revision >= 0); '
            . "END IF; "
            . "END $$"
        );
    }

    /**
     * Refuses to run: dropping the columns would delete the backgrounds players wrote.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Version20261105200000 cannot be reverted: dropping the core_playthrough background columns '
            . 'would delete the player backgrounds that were written.'
        );
    }
}
