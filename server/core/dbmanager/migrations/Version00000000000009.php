<?php

/**
 * Lets a requested NPC diary keep as many dialogue lines as diary.history_events allows.
 *
 * core_npc_diary_requested capped source_count at 30 while diary.history_events may be set up to 60, and the
 * requested diary now reads that setting (RequestedDiaryDAO::MAX_SOURCES). The cap is now 60, as for automatic
 * diaries (Version00000000000004). Running this again changes nothing. Rollback is refused: rows written with more
 * than 30 lines would not fit again.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version00000000000009 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Let requested NPC diaries read up to the diary.history_events maximum of 60 lines';
    }

    /**
     * Replaces the requested-entry check with one that allows up to 60 source lines.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_diary DROP CONSTRAINT IF EXISTS core_npc_diary_requested');
        $this->addSql(
            "ALTER TABLE core_npc_diary ADD CONSTRAINT core_npc_diary_requested CHECK (source <> 'requested' OR (status IN ('running', 'written') "
            . "AND operation_id IS NOT NULL AND source_digest ~ '^[0-9a-f]{64}$' AND jsonb_typeof(source_event_ids) = 'array' "
            . 'AND jsonb_array_length(source_event_ids) = source_count AND source_count BETWEEN 1 AND 60 '
            . 'AND first_event_id IS NOT NULL AND last_event_id IS NOT NULL AND wait_id IS NULL AND run_id IS NULL))'
        );
    }

    /**
     * Refuses rollback: entries written with more than 30 lines would violate the old check.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Requested diaries written with more than 30 source lines would break the old check.');
    }
}
