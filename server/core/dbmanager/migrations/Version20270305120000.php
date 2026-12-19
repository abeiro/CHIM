<?php

/** Allow The Blessings of Nature and its introductory rumour without opening other untyped quests. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270305120000 extends AbstractMigration
{
    private const NOTE = 'The Blessings of Nature uses T03Intro for its Whiterun rumour.';

    public function getDescription(): string
    {
        return 'Allow T03 dialogue and its T03Intro handoff';
    }

    public function up(Schema $schema): void
    {
        $this->addSql(
            "INSERT INTO core_vanilla_quest_rule (rule_kind, quest_plugin, quest_editor_id, target_plugin, target_editor_id, note) "
            . "VALUES ('allow_quest', 'Skyrim.esm', 'T03', NULL, NULL, :note), "
            . "('allow_cross_quest', 'Skyrim.esm', 'T03', 'Skyrim.esm', 'T03Intro', :note) ON CONFLICT DO NOTHING",
            ['note' => self::NOTE]
        );
    }

    public function down(Schema $schema): void
    {
        $this->addSql(
            "DELETE FROM core_vanilla_quest_rule WHERE quest_plugin = 'Skyrim.esm' AND quest_editor_id = 'T03' "
            . "AND note = :note AND (rule_kind = 'allow_quest' OR (rule_kind = 'allow_cross_quest' "
            . "AND target_plugin = 'Skyrim.esm' AND target_editor_id = 'T03Intro'))",
            ['note' => self::NOTE]
        );
    }
}
