<?php

/**
 * Renames the faction rule fields of saved action policies and writes return-message tokens with double braces.
 *
 * require_faction and forbid_faction (factions the game reports for the NPC) become require_game_faction and
 * forbid_game_faction; allow_factions and deny_factions (the NPC's Oghma knowledge tags) become allow_knowledge_tags
 * and deny_knowledge_tags. ActionEligibility only reads the new names.
 *
 * Return messages use {{npc}}, {{player}}, {{target}}, {{item}}, {{amount}} and {{result}}, like every other CHIM
 * text template, so a saved {npc} becomes {{npc}}. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270227090000 extends AbstractMigration
{
    // Old field name => new field name.
    private const RENAMES = [
        'require_faction' => 'require_game_faction',
        'forbid_faction' => 'forbid_game_faction',
        'allow_factions' => 'allow_knowledge_tags',
        'deny_factions' => 'deny_knowledge_tags',
    ];

    // A return-message token with one or two braces on each side.
    private const TOKEN = '\\{\\{?(npc|player|target|item|amount|result)\\}\\}?';

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Rename the faction rule fields of saved action policies and use {{...}} in return messages';
    }

    /**
     * Moves each old policy field to its new name and doubles the braces of return-message tokens.
     */
    public function up(Schema $schema): void
    {
        foreach (self::RENAMES as $from => $to) {
            $this->rename($from, $to);
        }
        $this->retoken('{{\\1}}');
    }

    /**
     * Moves the fields back to their old names and the tokens back to single braces.
     */
    public function down(Schema $schema): void
    {
        foreach (self::RENAMES as $from => $to) {
            $this->rename($to, $from);
        }
        $this->retoken('{\\1}');
    }

    // A row that already has the target name keeps it; the old field is dropped either way.
    private function rename(string $from, string $to): void
    {
        $this->addSql(
            "UPDATE core_action_custom SET policy = CASE WHEN jsonb_exists(policy, '{$to}') THEN policy - '{$from}'"
            . " ELSE (policy - '{$from}') || jsonb_build_object('{$to}', policy -> '{$from}') END"
            . " WHERE jsonb_exists(policy, '{$from}')"
        );
    }

    // Rewrites every token of the shipped and the user's return messages as $replacement.
    private function retoken(string $replacement): void
    {
        $pattern = self::TOKEN;
        $this->addSql("UPDATE core_action SET return_message = regexp_replace(return_message, E'{$this->escaped($pattern)}', '{$replacement}', 'g')"
            . " WHERE return_message ~ E'{$this->escaped($pattern)}'");
        $this->addSql("UPDATE core_action_custom SET overrides = jsonb_set(overrides, '{return_message}',"
            . " to_jsonb(regexp_replace(overrides ->> 'return_message', E'{$this->escaped($pattern)}', '{$replacement}', 'g')))"
            . " WHERE jsonb_typeof(overrides -> 'return_message') = 'string' AND overrides ->> 'return_message' ~ E'{$this->escaped($pattern)}'");
    }

    // Doubles the backslashes for an E'' string literal.
    private function escaped(string $pattern): string
    {
        return str_replace('\\', '\\\\', $pattern);
    }
}
