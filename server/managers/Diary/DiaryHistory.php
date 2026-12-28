<?php

/**
 * Reads everything the player's character saw and remembers since the last written diary entry, for diary.since_last_entry.
 *
 * The events are the lasting lines of the scene history the player was present
 * for (ContextManager::recentHistory()). The memories follow them. Both keep
 * the newest that fit.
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
     * Tells whether the option is on.
     */
    public static function enabled(): bool
    {
        return (new ConfigManager())->isOn(ConfigManager::DIARY_SINCE_LAST_ENTRY);
    }

    /**
     * Returns the prompt blocks and the newest event in them.
     *
     * @param array{int, int, int}|null $after The last entry's newest moment [gamets, gametm, event ID].
     * @param array{int, int} $through The moment to read up to [gamets, gametm].
     * @param list<int> $sentEventIds Events the prompt already carries.
     * @return array{blocks: list<string>, newest: ?array{event_id: int, gamets: int, gametm: int}}
     */
    public static function read(string $playthroughId, ?array $after, array $through, array $sentEventIds): array
    {
        $lines = ContextManager::createDefault()->recentHistory(new DialogueContextRequest(
            $playthroughId,
            $through[0],
            $through[1],
            maxEvents: self::MAX_EVENTS,
            maxTokens: self::MAX_TOKENS,
            withoutIdleActions: true,
        ), withoutExpiring: true, playerWitnessed: true, after: $after);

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
        $found = Memory::findForPlayerDiary($playthroughId, $after === null ? null : [$after[0], $after[1]], $through, self::MAX_MEMORIES);
        foreach ($found as $memory) {
            // An NPC's own memory is told from its side, so it is labelled with its name.
            $text = ($memory['owner'] === null ? '' : "As {$memory['owner']} remembers it: ")
                . mb_substr(trim($memory['text']), 0, self::MAX_LINE_CHARS);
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
            $blocks[] = "Memories of scenes you were in " . ($after === null ? 'so far' : 'since the last diary entry') . ", oldest first:\n" . implode("\n", array_reverse($memories));
        }

        return ['blocks' => $blocks, 'newest' => $newest];
    }

    private static function stamped(int $gamets, string $text): string
    {
        $clock = WorldManager::clock($gamets);

        return "[{$clock['date']}, {$clock['time']}] {$text}";
    }
}
