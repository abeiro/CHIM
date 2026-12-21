<?php

/**
 * Lets an automatic NPC diary (after_wait, after_sleep) keep as many history lines as its Auto Diary setting allows.
 *
 * core_npc_diary_automatic capped source_count at 30 while diary.history_events may be set up to 60 in the settings,
 * so an entry that read more than 30 lines failed on the check and was never written. The cap is now 60, the top of
 * that setting's range (ConfigManager::DIARY_HISTORY_EVENTS). Requested and Background Life rows keep their own rules.
 * Running this again changes nothing. Rollback is refused: rows written with more than 30 lines would not fit again.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version00000000000004 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Let automatic NPC diaries read up to the diary.history_events maximum of 60 lines';
    }

    /**
     * Replaces the automatic-entry check with one that allows up to 60 source lines.
     */
    public function up(Schema $schema): void
    {
        $hex = "~ '^[0-9a-f]{64}$'";
        $sources = "jsonb_typeof(source_event_ids) = 'array' AND jsonb_array_length(source_event_ids) = source_count AND source_count BETWEEN 1 AND 60";
        $this->addSql('ALTER TABLE core_npc_diary DROP CONSTRAINT IF EXISTS core_npc_diary_automatic');
        $this->addSql(
            "ALTER TABLE core_npc_diary ADD CONSTRAINT core_npc_diary_automatic CHECK (source NOT IN ('after_wait', 'after_sleep') OR (wait_id IS NOT NULL "
            . "AND wait_event_id IS NOT NULL AND session_id IS NOT NULL AND consent_id IS NOT NULL AND destination_digest {$hex} "
            . "AND source_digest {$hex} AND {$sources} AND last_event_id IS NOT NULL AND operation_id IS NULL AND run_id IS NULL))"
        );
    }

    /**
     * Refuses rollback: entries written with more than 30 lines would violate the old check.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Automatic diaries written with more than 30 source lines would break the old check.');
    }
}
