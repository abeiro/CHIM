<?php

/**
 * Adds the vanilla quest decision tables: the hand-kept block and allow rules and the log of decisions.
 *
 * core_vanilla_quest_rule is the small hand-kept list the server applies to a
 * vanilla or modded quest line the decision model picked. Quests are named the
 * way the game names them at runtime: the plugin that first defines the form
 * and the quest's editor ID, both compared without regard to case. A rule is
 * one of:
 *   block_quest        no line of this quest is ever run;
 *   block_quest_type   no line of a quest of this type is ever run (seeded: main,
 *                      civil_war, dawnguard and dragonborn, the story lines);
 *   allow_cross_quest  a line of this quest may set stages of the named target
 *                      quest, or of every quest of the target plugin when the
 *                      target editor ID is NULL. Without one, a line that sets
 *                      another quest's stage is never run.
 * The seeds are written once and only when missing, so running the migration
 * again, or on an upgraded database whose rules someone already edited, adds
 * nothing and changes nothing.
 *
 * core_vanilla_quest_decision records one decision per played NPC reply of a
 * playthrough (its queued message ID), so a retried request gets the stored
 * decision back and never asks the model twice. Shadow and live decisions are
 * both recorded. The row holds no prompt or reply text, only form keys,
 * probabilities and the outcome. Deleting a playthrough removes its decisions.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261201090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_vanilla_quest_rule (seeded) and core_vanilla_quest_decision for vanilla quest dialogue decisions';
    }

    /**
     * Creates both tables and adds the missing seed rules; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_vanilla_quest_rule ('
            . 'rule_id SERIAL NOT NULL, '
            . 'rule_kind TEXT NOT NULL, '
            . 'quest_plugin TEXT NULL, '
            . 'quest_editor_id TEXT NULL, '
            . 'quest_type TEXT NULL, '
            . 'target_plugin TEXT NULL, '
            . 'target_editor_id TEXT NULL, '
            . 'note TEXT NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_vanilla_quest_rule_pkey PRIMARY KEY (rule_id), '
            . "CONSTRAINT core_vanilla_quest_rule_shape CHECK ("
            . "(rule_kind = 'block_quest' AND quest_plugin IS NOT NULL AND quest_editor_id IS NOT NULL "
            . 'AND quest_type IS NULL AND target_plugin IS NULL AND target_editor_id IS NULL) OR '
            . "(rule_kind = 'block_quest_type' AND quest_type IS NOT NULL AND quest_plugin IS NULL "
            . 'AND quest_editor_id IS NULL AND target_plugin IS NULL AND target_editor_id IS NULL) OR '
            . "(rule_kind = 'allow_cross_quest' AND quest_plugin IS NOT NULL AND quest_editor_id IS NOT NULL "
            . 'AND quest_type IS NULL AND target_plugin IS NOT NULL))'
            . ')'
        );
        // One rule per key; the seeds below rely on it to stay single.
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_vanilla_quest_rule_key ON core_vanilla_quest_rule ('
            . "rule_kind, lower(COALESCE(quest_plugin, '')), lower(COALESCE(quest_editor_id, '')), "
            . "COALESCE(quest_type, ''), lower(COALESCE(target_plugin, '')), lower(COALESCE(target_editor_id, '')))"
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_vanilla_quest_decision ('
            . 'decision_id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'message_id BIGINT NOT NULL, '
            . 'request_id TEXT NOT NULL, '
            . 'mode TEXT NOT NULL, '
            . 'outcome TEXT NOT NULL, '
            . 'reason TEXT NULL, '
            . 'options_count INT NOT NULL, '
            . 'chosen_info TEXT NULL, '
            . 'chosen_quest TEXT NULL, '
            . 'probability DOUBLE PRECISION NULL, '
            . 'result JSONB NOT NULL, '
            . 'decided_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_vanilla_quest_decision_pkey PRIMARY KEY (decision_id), '
            . 'CONSTRAINT core_vanilla_quest_decision_message UNIQUE (playthrough_id, message_id), '
            . "CONSTRAINT core_vanilla_quest_decision_mode CHECK (mode IN ('shadow', 'live')), "
            . 'CONSTRAINT core_vanilla_quest_decision_options CHECK (options_count BETWEEN 1 AND 32), '
            . 'CONSTRAINT core_vanilla_quest_decision_probability CHECK (probability IS NULL OR probability BETWEEN 0 AND 1), '
            . "CONSTRAINT core_vanilla_quest_decision_result CHECK (jsonb_typeof(result) = 'object'), "
            . 'CONSTRAINT core_vanilla_quest_decision_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );

        // The story lines' gates stay on the game's own dialogue menu. The values are the quest types the
        // game sends (VanillaQuestDecisionRequest::QUEST_TYPES).
        foreach (['main', 'civil_war', 'dawnguard', 'dragonborn'] as $type) {
            $this->addSql(
                'INSERT INTO core_vanilla_quest_rule (rule_kind, quest_type, note) '
                . "VALUES ('block_quest_type', :type, 'Story line gates stay on the game''s own dialogue menu.') "
                . 'ON CONFLICT DO NOTHING',
                ['type' => $type]
            );
        }
        // Saints and Seducers sells its Elytra pets through quests of the Creation Club master it overrides.
        foreach ([
            'EC_SS_ElytraPetAcquisition_Dementia',
            'EC_SS_ElytraPetAdoption_Dementia',
            'EC_SS_ElytraPetAcquisition_Mania',
            'EC_SS_ElytraPetAdoption_Mania',
        ] as $target) {
            $this->addSql(
                'INSERT INTO core_vanilla_quest_rule (rule_kind, quest_plugin, quest_editor_id, target_plugin, target_editor_id, note) '
                . "VALUES ('allow_cross_quest', 'Skyrim Extended Cut - Saints and Seducers.esp', 'EC_SS_AsylumDialogueQuest', "
                . "'ccBGSSSE025-AdvDSGS.esm', :target, 'Pet purchases set the Elytra pet quest stages.') "
                . 'ON CONFLICT DO NOTHING',
                ['target' => $target]
            );
        }
    }

    /**
     * Drops both tables. Decisions are a log and rules are hand-kept seeds, so nothing the player authored is lost.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_vanilla_quest_decision');
        $this->addSql('DROP TABLE IF EXISTS core_vanilla_quest_rule');
    }
}
