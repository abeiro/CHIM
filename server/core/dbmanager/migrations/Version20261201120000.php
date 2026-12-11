<?php

/**
 * Adds the quest milestone ledger and the dynamic Oghma layer.
 *
 * core_game_milestone records, once per playthrough, a watched quest stage
 * the game reports as done or a watched actor it reports as dead. Only what
 * the server asked the game to watch is ever stored, so the table stays a
 * few hundred rows per playthrough. A milestone carries the game time it
 * belongs to, so loading an earlier save deletes the later ones
 * (PlaythroughDAO::discardEventsAfter()).
 *
 * core_oghma_update holds the dynamic Oghma appends: text and tags added to
 * an existing article's basic or advanced level for one playthrough. A
 * rule-made append belongs to the milestone that caused it and goes with it;
 * a manual append has no milestone and is cut by its own game time. Rows are
 * never edited, only suppressed or restored, so supplied and authored lore is
 * extended and never rewritten.
 *
 * Both tables are created only when missing and no existing row is touched,
 * so a fresh install and an upgrade end the same.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261201120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_game_milestone and core_oghma_update for dynamic Oghma updates from quest progress';
    }

    /**
     * Creates both tables and their indexes when missing; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_game_milestone ('
            . 'milestone_id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'kind TEXT NOT NULL, '
            . 'subject_plugin TEXT NOT NULL, '
            . 'subject_form_id TEXT NOT NULL, '
            . 'subject_editor_id TEXT NULL, '
            . 'stage INT NULL, '
            . 'log_entry SMALLINT NULL, '
            . "aliases JSONB NOT NULL DEFAULT '{}', "
            . 'gamets BIGINT NOT NULL, '
            . 'gametm BIGINT NOT NULL, '
            . 'detected_by TEXT NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'recorded_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_game_milestone_pkey PRIMARY KEY (milestone_id), '
            . "CONSTRAINT core_game_milestone_kind CHECK (kind IN ('quest_stage', 'actor_death')), "
            . "CONSTRAINT core_game_milestone_stage CHECK ((kind = 'quest_stage') = (stage IS NOT NULL)), "
            . "CONSTRAINT core_game_milestone_form CHECK (subject_form_id ~ '^[0-9A-F]{6}$'), "
            . "CONSTRAINT core_game_milestone_detected CHECK (detected_by IN ('live', 'snapshot')), "
            . "CONSTRAINT core_game_milestone_aliases CHECK (jsonb_typeof(aliases) = 'object'), "
            . 'CONSTRAINT core_game_milestone_time CHECK (gamets >= 0 AND gametm >= 0), '
            . 'CONSTRAINT core_game_milestone_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        // One row per milestone per playthrough: a repeat, a retry or an overlapping snapshot inserts nothing.
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_game_milestone_key ON core_game_milestone '
            . '(playthrough_id, kind, lower(subject_plugin), subject_form_id, COALESCE(stage, -1))'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_game_milestone_time_idx ON core_game_milestone (playthrough_id, gamets)');

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_oghma_update ('
            . 'update_id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'milestone_id BIGINT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'gametm BIGINT NOT NULL, '
            . 'topic TEXT NOT NULL, '
            . 'basic_text TEXT NULL, '
            . 'basic_tags TEXT NULL, '
            . 'advanced_text TEXT NULL, '
            . 'advanced_tags TEXT NULL, '
            . 'source TEXT NOT NULL, '
            . 'rule_id TEXT NULL, '
            . 'append_index SMALLINT NOT NULL DEFAULT 0, '
            . "status TEXT NOT NULL DEFAULT 'active', "
            . "provenance JSONB NOT NULL DEFAULT '{}', "
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_oghma_update_pkey PRIMARY KEY (update_id), '
            . "CONSTRAINT core_oghma_update_source CHECK (source IN ('rule', 'manual', 'model')), "
            . "CONSTRAINT core_oghma_update_status CHECK (status IN ('active', 'suppressed', 'pending')), "
            . "CONSTRAINT core_oghma_update_rule CHECK ((source = 'rule') = (rule_id IS NOT NULL AND milestone_id IS NOT NULL)), "
            . 'CONSTRAINT core_oghma_update_content CHECK (COALESCE(basic_text, basic_tags, advanced_text, advanced_tags) IS NOT NULL), '
            . "CONSTRAINT core_oghma_update_provenance CHECK (jsonb_typeof(provenance) = 'object'), "
            . 'CONSTRAINT core_oghma_update_time CHECK (gamets >= 0 AND gametm >= 0), '
            . 'CONSTRAINT core_oghma_update_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_oghma_update_milestone_fk FOREIGN KEY (milestone_id) '
            . 'REFERENCES core_game_milestone (milestone_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_oghma_update_rule_key ON core_oghma_update '
            . '(milestone_id, rule_id, append_index) WHERE milestone_id IS NOT NULL'
        );
        $this->addSql(
            "CREATE INDEX IF NOT EXISTS core_oghma_update_topic_idx ON core_oghma_update (playthrough_id, topic) WHERE status = 'active'"
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_oghma_update_time_idx ON core_oghma_update (playthrough_id, gamets)');
    }

    /**
     * Drops both tables. They hold only what one playthrough's game reported and the appends made from it.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_oghma_update');
        $this->addSql('DROP TABLE IF EXISTS core_game_milestone');
    }
}
