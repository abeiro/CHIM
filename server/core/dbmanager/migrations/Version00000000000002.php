<?php

/**
 * Records when the game actually ran a live vanilla quest decision, so the hourly run cap counts only those.
 *
 * core_vanilla_quest_decision gains ran_at, set once when the game reports that
 * it dispatched the line (POST /api/v1/quests/vanilla-ran). A run the player
 * cancelled, the game refused or a newer decision replaced keeps it NULL and no
 * longer uses up quest.vanilla.max_runs_per_hour. The run index moves from the
 * decision time of every "run" row to ran_at. Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version00000000000002 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Record when the game ran a live vanilla quest decision, and count only those runs';
    }

    /**
     * Adds ran_at and replaces the run index with one on it.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_vanilla_quest_decision ADD COLUMN IF NOT EXISTS ran_at TIMESTAMP(6) WITH TIME ZONE NULL');
        $this->addSql('DROP INDEX IF EXISTS core_vanilla_quest_decision_runs');
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_vanilla_quest_decision_ran ON core_vanilla_quest_decision '
            . '(playthrough_id, ran_at) WHERE ran_at IS NOT NULL'
        );
    }

    /**
     * Drops ran_at and puts the index on decided runs back.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_vanilla_quest_decision_ran');
        $this->addSql('ALTER TABLE core_vanilla_quest_decision DROP COLUMN IF EXISTS ran_at');
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_vanilla_quest_decision_runs ON core_vanilla_quest_decision '
            . "(playthrough_id, decided_at) WHERE outcome = 'run'"
        );
    }
}
