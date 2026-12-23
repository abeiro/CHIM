<?php

/**
 * Add the sentiment recalculation jobs of the sentiments trial.
 *
 * A row asks the "sentiments" worker to replay one directed pair from where its history starts, with the current
 * settings. The worker advances the job's own engine state pass by pass (within the hourly request budget) and,
 * once it has caught up, replaces the pair's snapshots with the result and deletes the row; until then the old
 * snapshots keep answering the prompt. The cursor references the newest event and diary the job read, ON DELETE
 * SET NULL: a load that removes them leaves the job pointing nowhere, and the worker starts it over.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version00000000000008 extends AbstractMigration
{
    /** Describe the change in the database status list. */
    public function getDescription(): string
    {
        return 'Add sentiment recalculation jobs';
    }

    /** Create the table with its keys, checks and comment. */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE core_npc_sentiment_recalculation (
                id bigserial PRIMARY KEY,
                playthrough_id uuid NOT NULL REFERENCES core_playthrough(playthrough_id) ON DELETE CASCADE,
                source_character_id integer NOT NULL REFERENCES core_npc(character_id) ON DELETE CASCADE,
                target_kind text NOT NULL,
                target_character_id integer REFERENCES core_npc(character_id) ON DELETE CASCADE,
                cursor_event_id bigint REFERENCES core_context_event(id) ON DELETE SET NULL,
                cursor_diary_id bigint REFERENCES core_npc_diary(id) ON DELETE SET NULL,
                state jsonb NOT NULL,
                evaluations integer NOT NULL DEFAULT 0,
                requests integer NOT NULL DEFAULT 0,
                estimated_evaluations integer,
                estimated_requests integer,
                requested_at timestamptz NOT NULL DEFAULT now(),
                updated_at timestamptz NOT NULL DEFAULT now(),
                CONSTRAINT core_npc_sentiment_recalculation_target_check CHECK (
                    (target_kind = 'player' AND target_character_id IS NULL)
                    OR (target_kind = 'npc' AND target_character_id IS NOT NULL AND target_character_id <> source_character_id)
                ),
                CONSTRAINT core_npc_sentiment_recalculation_counts_check CHECK (evaluations >= 0 AND requests >= 0),
                CONSTRAINT core_npc_sentiment_recalculation_state_check CHECK (jsonb_typeof(state) = 'object')
            )
            SQL);
        $this->addSql('CREATE UNIQUE INDEX core_npc_sentiment_recalculation_pair_idx ON core_npc_sentiment_recalculation '
            . '(playthrough_id, source_character_id, target_kind, COALESCE(target_character_id, 0))');
        $this->addSql('CREATE INDEX core_npc_sentiment_recalculation_event_idx ON core_npc_sentiment_recalculation (cursor_event_id)');
        $this->addSql('CREATE INDEX core_npc_sentiment_recalculation_diary_idx ON core_npc_sentiment_recalculation (cursor_diary_id)');
        $this->addSql('CREATE INDEX core_npc_sentiment_recalculation_source_idx ON core_npc_sentiment_recalculation (source_character_id)');
        $this->addSql("COMMENT ON TABLE core_npc_sentiment_recalculation IS 'Pending recalculation of one directed sentiment pair; the sentiments worker advances it and replaces the snapshots when done.'");
    }

    /** Remove the table; pending recalculations are lost and the snapshots stay as they were. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_npc_sentiment_recalculation');
    }
}
