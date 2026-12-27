<?php

/**
 * Reads everything a diary author saw and remembers since its last written entry, for diary.since_last_entry.
 *
 * The events are the lasting lines the author's own dialogue history would
 * show (ContextManager::recentHistory()); for the player, only those it was
 * present for. The memories follow them. Both keep the newest that fit.
 */
declare(strict_types=1);

namespace Chim\Managers\Diary;

use Chim\Core\Entities\System\Memory;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\ContextManager\CommentHistory;
use Chim\Managers\ContextManager\ContextManager;
use Chim\Managers\ContextManager\DialogueContextRequest;
use Chim\Managers\WorldManager\WorldManager;

final class DiaryHistory
{
    private const MAX_EVENTS = 400;
    private const MAX_TOKENS = 12000;
    private const MAX_LINE_CHARS = 600;
    private const MAX_EVENT_CHARS = 32000;
    private const MAX_MEMORIES = 100;
    private const MAX_MEMORY_CHARS = 8000;

    /**
     * Tells whether the option is on for this NPC, or globally for the player (null).
     */
    public static function enabled(?int $characterId): bool
    {
        return (new ConfigManager())->isOn(ConfigManager::DIARY_SINCE_LAST_ENTRY, $characterId);
    }

    /**
     * Returns the prompt blocks and the newest event in them.
     *
     * @param int|null $characterId The NPC, or null for the player.
     * @param array{int, int, int}|null $after The last entry's newest moment [gamets, gametm, event ID].
     * @param array{int, int} $through The moment to read up to [gamets, gametm].
     * @param list<int> $sentEventIds Events the prompt already carries.
     * @return array{blocks: list<string>, newest: ?array{event_id: int, gamets: int, gametm: int}}
     */
    public static function read(string $playthroughId, ?int $characterId, ?array $after, array $through, array $sentEventIds): array
    {
        $lines = ContextManager::createDefault()->recentHistory(new DialogueContextRequest(
            $playthroughId,
            $through[0],
            $through[1],
            maxEvents: self::MAX_EVENTS,
            maxTokens: self::MAX_TOKENS,
            npcCharacterId: $characterId,
            withoutIdleActions: true,
        ), withoutExpiring: true, playerWitnessed: $characterId === null, after: $after);

        $sent = array_flip($sentEventIds);
        $events = [];
        $newest = null;
        $total = 0;
        foreach (array_reverse($lines) as $line) {
            $type = (string) ($line['event_type'] ?? '');
            $text = is_string($line['text'] ?? null) ? trim($line['text']) : '';
            if (!is_int($line['event_id'] ?? null) || isset($sent[$line['event_id']]) || $text === '' || CommentHistory::isNoise($type, $text)) {
                continue;
            }
            if (in_array($type, CommentHistory::SPOKEN_TYPES, true)) {
                $speaker = is_string($line['speaker'] ?? null) && $line['speaker'] !== '' ? $line['speaker'] : 'Someone';
                $listener = is_string($line['listener'] ?? null) && $line['listener'] !== '' ? " (to {$line['listener']})" : '';
                $text = $speaker . $listener . ': ' . $text;
            }
            $text = mb_substr($text, 0, self::MAX_LINE_CHARS);
            if ($total + mb_strlen($text) > self::MAX_EVENT_CHARS) {
                break;
            }
            $total += mb_strlen($text);
            $moment = ['event_id' => $line['event_id'], 'gamets' => (int) $line['gamets'], 'gametm' => (int) $line['gametm']];
            if ($newest === null || [$moment['gamets'], $moment['gametm']] > [$newest['gamets'], $newest['gametm']]) {
                $newest = $moment;
            }
            $events[] = self::stamped($moment['gamets'], $text);
        }

        $memories = [];
        $total = 0;
        $found = Memory::findForDiary($playthroughId, $characterId, $after === null ? null : [$after[0], $after[1]], $through, self::MAX_MEMORIES);
        foreach ($found as $memory) {
            $text = mb_substr(trim($memory['text']), 0, self::MAX_LINE_CHARS);
            if ($total + mb_strlen($text) > self::MAX_MEMORY_CHARS) {
                break;
            }
            $total += mb_strlen($text);
            $memories[] = self::stamped($memory['gamets'], $text);
        }

        $since = $after === null ? 'so far' : 'since the last diary entry';
        $blocks = [];
        if ($events !== []) {
            $blocks[] = "Everything else that happened {$since}, oldest first:\n" . implode("\n", array_reverse($events));
        }
        if ($memories !== []) {
            $blocks[] = "What you remember " . ($after === null ? 'so far' : 'from the time since the last diary entry') . ", oldest first:\n" . implode("\n", array_reverse($memories));
        }

        return ['blocks' => $blocks, 'newest' => $newest];
    }

    private static function stamped(int $gamets, string $text): string
    {
        $clock = WorldManager::clock($gamets);

        return "[{$clock['date']}, {$clock['time']}] {$text}";
    }
}
