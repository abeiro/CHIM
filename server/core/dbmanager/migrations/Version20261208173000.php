<?php

/**
 * Adds allow rules for live vanilla quest decisions, and an index to count live runs.
 *
 * core_vanilla_quest_rule gains three kinds, used when quest.vanilla.scope is
 * "allowlist" (the default):
 *   allow_quest        lines of this quest (plugin and editor ID) may run;
 *   allow_plugin       lines of every quest the plugin defines may run;
 *   allow_quest_type   lines of every quest of this type may run (seeded: side
 *                      and misc, the town and favor quests).
 * Block rules still win over every allow rule. The shape check is replaced by
 * one that keeps every existing kind as it was and adds the three, so rows
 * already stored stay valid. The seeds are written once and only when missing,
 * so running this again, or on a database whose rules someone already edited,
 * adds nothing and changes nothing.
 *
 * core_vanilla_quest_decision gets a partial index on the live runs of a
 * playthrough by time, which the hourly run cap reads.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261208173000 extends AbstractMigration
{
    /** Quest types allowed out of the box: radiant favors, town and side quests. */
    private const SEEDED_TYPES = ['side', 'misc'];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow rules for live vanilla quest decisions, and an index on live runs';
    }

    /**
     * Replaces the rule shape check, seeds the allowed quest types and adds the run index.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_vanilla_quest_rule DROP CONSTRAINT IF EXISTS core_vanilla_quest_rule_shape');
        $this->addSql(self::shapeCheck(true));
        foreach (self::SEEDED_TYPES as $type) {
            $this->addSql(
                'INSERT INTO core_vanilla_quest_rule (rule_kind, quest_type, note) '
                . "VALUES ('allow_quest_type', :type, 'Town, favor and side quests may run their own lines.') "
                . 'ON CONFLICT DO NOTHING',
                ['type' => $type]
            );
        }
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_vanilla_quest_decision_runs ON core_vanilla_quest_decision '
            . "(playthrough_id, decided_at) WHERE outcome = 'run'"
        );
    }

    /**
     * Removes the allow rules and puts the original shape check back.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_vanilla_quest_decision_runs');
        $this->addSql("DELETE FROM core_vanilla_quest_rule WHERE rule_kind IN ('allow_quest', 'allow_plugin', 'allow_quest_type')");
        $this->addSql('ALTER TABLE core_vanilla_quest_rule DROP CONSTRAINT IF EXISTS core_vanilla_quest_rule_shape');
        $this->addSql(self::shapeCheck(false));
    }

    /**
     * Returns the ADD CONSTRAINT statement of the rule shape check, with or without the allow kinds.
     */
    private static function shapeCheck(bool $withAllowKinds): string
    {
        $shapes = [
            "(rule_kind = 'block_quest' AND quest_plugin IS NOT NULL AND quest_editor_id IS NOT NULL "
            . 'AND quest_type IS NULL AND target_plugin IS NULL AND target_editor_id IS NULL)',
            "(rule_kind = 'block_quest_type' AND quest_type IS NOT NULL AND quest_plugin IS NULL "
            . 'AND quest_editor_id IS NULL AND target_plugin IS NULL AND target_editor_id IS NULL)',
            "(rule_kind = 'allow_cross_quest' AND quest_plugin IS NOT NULL AND quest_editor_id IS NOT NULL "
            . 'AND quest_type IS NULL AND target_plugin IS NOT NULL)',
        ];
        if ($withAllowKinds) {
            $shapes[] = "(rule_kind = 'allow_quest' AND quest_plugin IS NOT NULL AND quest_editor_id IS NOT NULL "
                . 'AND quest_type IS NULL AND target_plugin IS NULL AND target_editor_id IS NULL)';
            $shapes[] = "(rule_kind = 'allow_plugin' AND quest_plugin IS NOT NULL AND quest_editor_id IS NULL "
                . 'AND quest_type IS NULL AND target_plugin IS NULL AND target_editor_id IS NULL)';
            $shapes[] = "(rule_kind = 'allow_quest_type' AND quest_type IS NOT NULL AND quest_plugin IS NULL "
                . 'AND quest_editor_id IS NULL AND target_plugin IS NULL AND target_editor_id IS NULL)';
        }

        return 'ALTER TABLE core_vanilla_quest_rule ADD CONSTRAINT core_vanilla_quest_rule_shape CHECK (' . implode(' OR ', $shapes) . ')';
    }
}
