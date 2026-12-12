<?php

/**
 * Writes an NPC's recent history as the short list of lines an unprompted line is based on.
 *
 * The history is the one the NPC has in a dialogue (ContextManager::recentHistory()). What somebody said is
 * written "Speaker (to Listener): text", so the model knows who said it; what happened is told as it is.
 * Lines that tell nothing, such as who sat down or drew a weapon, are left out, so a busy room does not push
 * the conversation out of the list.
 */
declare(strict_types=1);

namespace Chim\Managers\ContextManager;

use Chim\Managers\ConfigManager\ConfigManager;

final class CommentHistory
{
    // Event types whose text somebody says.
    public const SPOKEN_TYPES = ['dialogue', 'ambient_dialogue', 'menu_dialogue'];
    // The longest list, also when the NPC's own context.max_events is higher.
    public const MAX_LINES = 30;
    private const MAX_LINE_CHARS = 500;
    // How far back events are read. Idle NPCs can leave over a hundred furniture events after the last thing said.
    private const READ_EVENTS = 400;
    private const READ_TOKENS = 40000;
    // Lines that tell nothing, by event type: furniture, weapons in hand, and menu topics the game never shows.
    private const NOISE = [
        'npc.action' => '/ (?:(?:starts|stops) using the|draws|sheathes) /',
        'player.action' => '/ (?:(?:starts|stops) using the|draws|sheathes) /',
        'menu_dialogue' => '/\A(?:DialogueGeneric\w*|\(Invisible .*\))\z/',
    ];

    /**
     * Reads the newest lines the NPC knows at the given game time, oldest first, within its own context limits.
     *
     * @return list<string>
     */
    public static function read(ContextManager $context, ConfigManager $config, string $playthroughId, int $gamets, int $gametm, int $npcId): array
    {
        $limit = min(self::MAX_LINES, (int) $config->getForCharacter(ConfigManager::CONTEXT_MAX_EVENTS, $npcId));
        $tokens = (int) $config->getForCharacter(ConfigManager::CONTEXT_MAX_TOKENS, $npcId);

        return self::lines($context->recentHistory(new DialogueContextRequest(
            $playthroughId,
            $gamets,
            $gametm,
            maxEvents: self::READ_EVENTS,
            maxTokens: max(self::READ_TOKENS, $tokens),
            npcCharacterId: $npcId,
        )), $limit, $tokens);
    }

    /**
     * Writes history lines as text and keeps the newest that fit, oldest first.
     *
     * @param list<array<string, mixed>> $history Lines as ContextManager::recentHistory() returns them.
     * @param int $maxTokens The room for all lines, at the usual four characters per token.
     * @return list<string>
     */
    public static function lines(array $history, int $limit, int $maxTokens): array
    {
        $kept = [];
        $characters = 0;
        foreach (array_reverse($history) as $line) {
            $type = (string) ($line['event_type'] ?? '');
            $text = is_string($line['text'] ?? null) ? trim($line['text']) : '';
            if ($text === '' || self::isNoise($type, $text)) {
                continue;
            }
            $text = mb_substr($text, 0, self::MAX_LINE_CHARS);
            if (in_array($type, self::SPOKEN_TYPES, true)) {
                $listener = is_string($line['listener'] ?? null) ? " (to {$line['listener']})" : '';
                $text = ($line['speaker'] ?? 'Someone') . $listener . ': ' . $text;
            }
            $characters += mb_strlen($text);
            if (count($kept) >= $limit || ($kept !== [] && $characters > 4 * $maxTokens)) {
                break;
            }
            $kept[] = $text;
        }

        return array_reverse($kept);
    }

    /**
     * Tells whether a history line says nothing about the people in it.
     */
    public static function isNoise(string $eventType, string $text): bool
    {
        $pattern = self::NOISE[$eventType] ?? null;

        return $pattern !== null && preg_match($pattern, $text) === 1;
    }
}
