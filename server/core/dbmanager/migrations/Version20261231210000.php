<?php

/**
 * Lets the game record the houses the player owns and the player's bounty in each hold as milestones.
 *
 * house_owned records that the player owns a house's interior cell; a house is never un-owned, so it joins the kinds
 * stored once per playthrough. hold_bounty records the player's bounty in a hold (in aliases) each time it changes, so
 * it gets its own key by hold and game time. Neither has a stage. No row is changed, and running it again changes
 * nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231210000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow house_owned and hold_bounty milestones in core_game_milestone';
    }

    /**
     * Widens the kind check, adds house_owned to the once-per-playthrough key and adds a hold_bounty key.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_game_milestone DROP CONSTRAINT IF EXISTS core_game_milestone_kind, '
            . "ADD CONSTRAINT core_game_milestone_kind CHECK (kind IN ('quest_stage', 'actor_death', 'hold_owner', 'hold_jarl', 'house_owned', 'hold_bounty'))"
        );
        $this->addSql('DROP INDEX IF EXISTS core_game_milestone_key');
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_key ON core_game_milestone '
            . "(playthrough_id, kind, lower(subject_plugin), subject_form_id, COALESCE(stage, -1)) WHERE kind IN ('quest_stage', 'actor_death', 'house_owned')"
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_bounty_key ON core_game_milestone '
            . "(playthrough_id, lower(subject_plugin), subject_form_id, gamets, gametm) WHERE kind = 'hold_bounty'"
        );
    }

    /**
     * Removes the house_owned and hold_bounty milestones, then restores the earlier key and kind check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_game_milestone WHERE kind IN ('house_owned', 'hold_bounty')");
        $this->addSql('DROP INDEX IF EXISTS core_game_milestone_bounty_key');
        $this->addSql('DROP INDEX IF EXISTS core_game_milestone_key');
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_key ON core_game_milestone '
            . "(playthrough_id, kind, lower(subject_plugin), subject_form_id, COALESCE(stage, -1)) WHERE kind IN ('quest_stage', 'actor_death')"
        );
        $this->addSql(
            'ALTER TABLE core_game_milestone DROP CONSTRAINT IF EXISTS core_game_milestone_kind, '
            . "ADD CONSTRAINT core_game_milestone_kind CHECK (kind IN ('quest_stage', 'actor_death', 'hold_owner', 'hold_jarl'))"
        );
    }
}
