<?php

/**
 * Lets the game record each hold's sitting Jarl and dragon attacks on towns as milestones.
 *
 * hold_jarl records that a hold's Jarl changed (the Jarl, or none, in aliases) and town_attack that a dragon attacked
 * a town; neither has a stage. Both can happen again later in a playthrough, so they get their own key by subject and
 * game time, and the once-per-playthrough key is narrowed to the kinds that are stored once (quest stages and deaths).
 * No row is changed, and running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231200000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow hold_jarl and town_attack milestones in core_game_milestone';
    }

    /**
     * Widens the kind check, narrows the once-per-playthrough key and adds a key for the repeatable world kinds.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_game_milestone DROP CONSTRAINT IF EXISTS core_game_milestone_kind, '
            . "ADD CONSTRAINT core_game_milestone_kind CHECK (kind IN ('quest_stage', 'actor_death', 'hold_owner', 'hold_jarl', 'town_attack'))"
        );
        $this->addSql('DROP INDEX IF EXISTS core_game_milestone_key');
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_key ON core_game_milestone '
            . "(playthrough_id, kind, lower(subject_plugin), subject_form_id, COALESCE(stage, -1)) WHERE kind IN ('quest_stage', 'actor_death')"
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_world_key ON core_game_milestone '
            . "(playthrough_id, kind, lower(subject_plugin), subject_form_id, gamets, gametm) WHERE kind IN ('hold_jarl', 'town_attack')"
        );
    }

    /**
     * Removes the hold_jarl and town_attack milestones, then restores the earlier key and kind check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_game_milestone WHERE kind IN ('hold_jarl', 'town_attack')");
        $this->addSql('DROP INDEX IF EXISTS core_game_milestone_world_key');
        $this->addSql('DROP INDEX IF EXISTS core_game_milestone_key');
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_key ON core_game_milestone '
            . "(playthrough_id, kind, lower(subject_plugin), subject_form_id, COALESCE(stage, -1)) WHERE kind <> 'hold_owner'"
        );
        $this->addSql(
            'ALTER TABLE core_game_milestone DROP CONSTRAINT IF EXISTS core_game_milestone_kind, '
            . "ADD CONSTRAINT core_game_milestone_kind CHECK (kind IN ('quest_stage', 'actor_death', 'hold_owner'))"
        );
    }
}
