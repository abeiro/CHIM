<?php

/**
 * Adds the quest comment tables of NarratorQuestCommentDAO: the shared cooldown and in-flight reservation of each
 * playthrough, and the quest objective states it already considered (api/v1/dialogue/request.php, dialogue.quest_comment).
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261126103000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_narrator_quest_comment and core_narrator_quest_occurrence for quest comments';
    }

    /**
     * Creates both tables; running it again changes nothing.
     *
     * A playthrough has at most one comment row: the database time its last
     * quest comment generated text, and the ticket and time of the comment
     * being generated now. An occurrence row marks one objective, in the
     * canonical form of a quest.objective_displayed payload, as considered in
     * one state; it has no game time, so loading an earlier save never brings
     * it back. Deleting a playthrough deletes its rows. Until this runs, the
     * quest comment request is skipped as unavailable.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_narrator_quest_comment ('
            . 'playthrough_id UUID NOT NULL, '
            . 'commented_at TIMESTAMP(6) WITH TIME ZONE NULL, '
            . 'ticket UUID NULL, '
            . 'reserved_at TIMESTAMP(6) WITH TIME ZONE NULL, '
            . 'PRIMARY KEY (playthrough_id), '
            . 'CONSTRAINT core_narrator_quest_comment_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_narrator_quest_occurrence ('
            . 'playthrough_id UUID NOT NULL, '
            . 'objective_state VARCHAR(9) NOT NULL, '
            . 'plugin VARCHAR(255) NOT NULL, '
            . 'baseid VARCHAR(8) NOT NULL, '
            . 'objective_index INTEGER NOT NULL, '
            . 'instance_id BIGINT NOT NULL, '
            . 'seen_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (playthrough_id, objective_state, plugin, baseid, objective_index, instance_id), '
            . "CONSTRAINT core_narrator_quest_occurrence_state CHECK (objective_state IN ('displayed', 'completed', 'failed')), "
            . 'CONSTRAINT core_narrator_quest_occurrence_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
    }

    /**
     * Drops both tables; quest comments are then skipped as unavailable again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_narrator_quest_occurrence');
        $this->addSql('DROP TABLE IF EXISTS core_narrator_quest_comment');
    }
}
