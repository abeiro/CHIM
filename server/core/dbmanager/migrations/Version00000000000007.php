<?php

/**
 * Add the sentiment relationship snapshots and the temporary decision cache of the sentiments trial.
 *
 * core_npc_sentiment_snapshot keeps the 17-dimension sentiment vector, its labels and the engine state of one
 * directed pair after each run of the "sentiments" worker. Its cursor references the newest context event and
 * diary it read, ON DELETE CASCADE: loading an older save deletes the newer events, which removes the snapshots
 * built from them, so the worker resumes from the newest one that survived. Phase 1 writes only NPC -> player rows
 * (target_kind 'player'); target_character_id is ready for NPC -> NPC.
 *
 * tmp_sentiment_decision_cache is deliberately not a core_ table: it is a temporary cache of decision model
 * replies, keyed by the SHA-256 of the request, kept only while the system is being tuned so a replay costs no
 * requests. SentimentDecisionCacheDAO is its only reader and writer. Drop it when the trial ends.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version00000000000007 extends AbstractMigration
{
    /** Describe the change in the database status list. */
    public function getDescription(): string
    {
        return 'Add sentiment relationship snapshots and the temporary sentiment decision cache';
    }

    /** Create both tables with their keys, checks and comments. */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE core_npc_sentiment_snapshot (
                id bigserial PRIMARY KEY,
                playthrough_id uuid NOT NULL REFERENCES core_playthrough(playthrough_id) ON DELETE CASCADE,
                source_character_id integer NOT NULL REFERENCES core_npc(character_id) ON DELETE CASCADE,
                target_kind text NOT NULL,
                target_character_id integer REFERENCES core_npc(character_id) ON DELETE CASCADE,
                cursor_gamets bigint NOT NULL,
                cursor_gametm bigint NOT NULL DEFAULT 0,
                cursor_event_id bigint REFERENCES core_context_event(id) ON DELETE CASCADE,
                cursor_diary_id bigint REFERENCES core_npc_diary(id) ON DELETE CASCADE,
                state jsonb NOT NULL,
                vector jsonb NOT NULL,
                labels jsonb NOT NULL,
                evaluations integer NOT NULL DEFAULT 0,
                created_at timestamptz NOT NULL DEFAULT now(),
                CONSTRAINT core_npc_sentiment_snapshot_target_check CHECK (
                    (target_kind = 'player' AND target_character_id IS NULL)
                    OR (target_kind = 'npc' AND target_character_id IS NOT NULL AND target_character_id <> source_character_id)
                ),
                CONSTRAINT core_npc_sentiment_snapshot_cursor_check CHECK (cursor_event_id IS NOT NULL OR cursor_diary_id IS NOT NULL),
                CONSTRAINT core_npc_sentiment_snapshot_evaluations_check CHECK (evaluations >= 0),
                CONSTRAINT core_npc_sentiment_snapshot_json_check CHECK (
                    jsonb_typeof(state) = 'object' AND jsonb_typeof(vector) = 'object' AND jsonb_typeof(labels) = 'array'
                )
            )
            SQL);
        $this->addSql('CREATE INDEX core_npc_sentiment_snapshot_pair_idx ON core_npc_sentiment_snapshot '
            . '(playthrough_id, source_character_id, target_kind, target_character_id, id DESC)');
        $this->addSql('CREATE INDEX core_npc_sentiment_snapshot_event_idx ON core_npc_sentiment_snapshot (cursor_event_id)');
        $this->addSql('CREATE INDEX core_npc_sentiment_snapshot_diary_idx ON core_npc_sentiment_snapshot (cursor_diary_id)');
        $this->addSql('CREATE INDEX core_npc_sentiment_snapshot_source_idx ON core_npc_sentiment_snapshot (source_character_id)');
        $this->addSql("COMMENT ON TABLE core_npc_sentiment_snapshot IS 'Sentiment vector, labels and engine state of one directed pair after a sentiments worker run; cascades from its cursor event or diary.'");

        $this->addSql(<<<'SQL'
            CREATE TABLE tmp_sentiment_decision_cache (
                cache_key char(64) PRIMARY KEY,
                model text NOT NULL,
                response jsonb NOT NULL,
                hits integer NOT NULL DEFAULT 0,
                created_at timestamptz NOT NULL DEFAULT now(),
                last_hit_at timestamptz,
                CONSTRAINT tmp_sentiment_decision_cache_key_check CHECK (cache_key ~ '^[0-9a-f]{64}$'),
                CONSTRAINT tmp_sentiment_decision_cache_hits_check CHECK (hits >= 0)
            )
            SQL);
        $this->addSql("COMMENT ON TABLE tmp_sentiment_decision_cache IS 'TEMPORARY: decision model replies of the sentiments trial, keyed by the SHA-256 of model, state and questions. Not a core_ table; SentimentDecisionCacheDAO owns it. Drop when the trial ends.'");
    }

    /** Remove both tables; the snapshots are rebuilt by the worker from the context events. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE tmp_sentiment_decision_cache');
        $this->addSql('DROP TABLE core_npc_sentiment_snapshot');
    }
}
