<?php

/**
 * Lets a Civil War hold change hands more than once in a playthrough.
 *
 * Every other milestone is stored once per playthrough. A hold_owner milestone
 * records one change of hands, so a hold that passes back and forth needs a
 * row per change: the unique key leaves hold_owner out, and hold_owner gets its
 * own key that includes the game time of the change. No row is changed, and
 * running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261201150000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Key hold_owner milestones by their game time so a hold can change hands again';
    }

    /**
     * Narrows the milestone key to kinds other than hold_owner and adds a hold_owner key by hold, side and game time.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_game_milestone_key');
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_key ON core_game_milestone '
            . "(playthrough_id, kind, lower(subject_plugin), subject_form_id, COALESCE(stage, -1)) WHERE kind <> 'hold_owner'"
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_hold_key ON core_game_milestone '
            . "(playthrough_id, lower(subject_plugin), subject_form_id, stage, gamets, gametm) WHERE kind = 'hold_owner'"
        );
    }

    /**
     * Keeps each hold side's first change only, then restores the single key over every kind.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "DELETE FROM core_game_milestone m WHERE m.kind = 'hold_owner' AND EXISTS (SELECT 1 FROM core_game_milestone o "
            . "WHERE o.kind = 'hold_owner' AND o.playthrough_id = m.playthrough_id AND lower(o.subject_plugin) = lower(m.subject_plugin) "
            . 'AND o.subject_form_id = m.subject_form_id AND o.stage = m.stage '
            . 'AND (o.gamets, o.gametm, o.milestone_id) < (m.gamets, m.gametm, m.milestone_id))'
        );
        $this->addSql('DROP INDEX IF EXISTS core_game_milestone_hold_key');
        $this->addSql('DROP INDEX IF EXISTS core_game_milestone_key');
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_key ON core_game_milestone '
            . '(playthrough_id, kind, lower(subject_plugin), subject_form_id, COALESCE(stage, -1))'
        );
    }
}
