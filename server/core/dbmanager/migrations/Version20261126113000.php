<?php

/**
 * Adds the two public NPC texts to core_npc: public_summary and public_appearance.
 *
 * They are what other NPCs may read about this NPC when it stands near the
 * player (see NearbyPublicProfiles). Every existing NPC keeps its row and
 * starts with both texts empty (NULL): nothing is copied from its core,
 * biography, appearance or any other field, so only an author who fills them
 * in opts the NPC in. The texts are VARCHAR(240) and VARCHAR(480), which keep
 * trailing spaces as written and refuse longer text. Running up() again
 * changes nothing. down() refuses while any NPC holds a non-empty public text;
 * otherwise it drops only these two columns.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261126113000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_npc.public_summary (240) and core_npc.public_appearance (480), empty by default';
    }

    /**
     * Adds both columns, skipping either when it already exists; no row is filled in.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_npc ADD COLUMN IF NOT EXISTS public_summary VARCHAR(240) DEFAULT NULL');
        $this->addSql('ALTER TABLE public.core_npc ADD COLUMN IF NOT EXISTS public_appearance VARCHAR(480) DEFAULT NULL');
    }

    /**
     * Drops both columns; every other column and row stays.
     *
     * Refuses while any NPC holds a non-empty public text, whitespace-only
     * included, because the text is kept as written and dropping it would lose
     * it. Clear the texts first. The ACCESS EXCLUSIVE lock, taken
     * first at the mode the drop needs, keeps a text from being written between
     * the check and the drop. Running down() again once the columns are gone
     * changes nothing.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE public.core_npc IN ACCESS EXCLUSIVE MODE');
        $this->addSql(
            "DO $$ BEGIN "
            . "IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_npc' AND column_name = 'public_summary') THEN "
            . "IF EXISTS (SELECT 1 FROM public.core_npc WHERE public_summary <> '') THEN "
            . "RAISE EXCEPTION 'NPC public summaries are stored; clear them before rolling back'; "
            . 'END IF; END IF; '
            . "IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_npc' AND column_name = 'public_appearance') THEN "
            . "IF EXISTS (SELECT 1 FROM public.core_npc WHERE public_appearance <> '') THEN "
            . "RAISE EXCEPTION 'NPC public appearances are stored; clear them before rolling back'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('ALTER TABLE public.core_npc DROP COLUMN IF EXISTS public_appearance');
        $this->addSql('ALTER TABLE public.core_npc DROP COLUMN IF EXISTS public_summary');
    }
}
