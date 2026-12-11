<?php

/**
 * Lets core_game_milestone record Civil War hold captures (kind hold_owner).
 *
 * A hold_owner milestone says a hold location passed to one side; its stage
 * is that side's number (1 Imperial, 2 Stormcloak), as the game's CWOwner
 * keyword data holds it. The kind and stage checks are replaced by ones that
 * also allow it; no row is changed, and running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261201140000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow hold_owner milestones in core_game_milestone for Civil War hold captures';
    }

    /**
     * Replaces the kind and stage checks with ones that also allow hold_owner with a side of 1 or 2.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_game_milestone DROP CONSTRAINT IF EXISTS core_game_milestone_kind, '
            . "ADD CONSTRAINT core_game_milestone_kind CHECK (kind IN ('quest_stage', 'actor_death', 'hold_owner'))"
        );
        $this->addSql(
            'ALTER TABLE core_game_milestone DROP CONSTRAINT IF EXISTS core_game_milestone_stage, '
            . "ADD CONSTRAINT core_game_milestone_stage CHECK ((kind IN ('quest_stage', 'hold_owner')) = (stage IS NOT NULL) "
            . "AND (kind <> 'hold_owner' OR stage IN (1, 2)))"
        );
    }

    /**
     * Removes the hold_owner milestones (and, through the foreign key, their appends), then restores the earlier checks.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_game_milestone WHERE kind = 'hold_owner'");
        $this->addSql(
            'ALTER TABLE core_game_milestone DROP CONSTRAINT IF EXISTS core_game_milestone_kind, '
            . "ADD CONSTRAINT core_game_milestone_kind CHECK (kind IN ('quest_stage', 'actor_death'))"
        );
        $this->addSql(
            'ALTER TABLE core_game_milestone DROP CONSTRAINT IF EXISTS core_game_milestone_stage, '
            . "ADD CONSTRAINT core_game_milestone_stage CHECK ((kind = 'quest_stage') = (stage IS NOT NULL))"
        );
    }
}
