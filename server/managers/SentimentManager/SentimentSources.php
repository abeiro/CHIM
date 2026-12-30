<?php

/**
 * Turns one NPC's stored events and diary entries into the ordered items the sentiment engine evaluates.
 *
 * It reads one direction, from the NPC toward its target: the player, or another NPC (Phase 2, see forNpc()):
 * - a dialogue chain (rows sharing chain_id) with at least one line the NPC said to the target is one "chain"
 *   item: those lines are evaluated together, the chain's other lines are context only (as in the POC);
 * - a background thought (bgl.thought, NPC actor) or a written diary entry that names the target is a "reflection";
 *   the player is named by the generic words, the full name or its first word, another NPC only by a full name;
 * - a combat_start with the NPC as actor and the target as target is a "combat";
 * - an items_transferred between the NPC and the target that is a trade or moves gold is a "transfer" (no model).
 * Every spoken line the NPC took part in is also kept as a "line" for the combat context.
 * A background conversation (bgl.conversation) is one chain of its own: its stored lines (the bgl field of the row),
 * each said by one of the two NPCs to the other, so each direction of the pair is evaluated once per talk on its own
 * lines; without its stored row the talk is skipped.
 *
 * A chain is only evaluated once it has settled: its last line was recorded at least SETTLE_SECONDS ago. The
 * first unsettled chain stops the list, so nothing after it is read out of order; the worker comes back later.
 */
declare(strict_types=1);

namespace Chim\Managers\SentimentManager;

use Chim\Lib\PlayerName;
use Chim\Managers\ContextManager\PhysicalFact;

final class SentimentSources
{
    public const SETTLE_SECONDS = 120;
    // Lines of one chain sent as context, newest kept.
    public const CHAIN_CONTEXT_LINES = 24;

    /**
     * @param int $characterId The NPC whose feelings are read.
     * @param string $npcName Its display name, used when a line carries none.
     * @param string $playerName The player's display name.
     * @param string $playerMatchName The player's name for the save (PlayerName::forSave()), or '' when unknown: then
     *     only the generic words ("the player") mark a reflection as being about the player, and are left as they are.
     * @param int|null $targetId The NPC the feelings are toward, or null for the player.
     * @param string $targetName That NPC's display name.
     * @param list<string> $targetMatchNames That NPC's full names that mark a reflection as being about it.
     */
    public function __construct(
        private readonly int $characterId,
        private readonly string $npcName,
        private readonly string $playerName,
        private readonly string $playerMatchName,
        private readonly ?int $targetId = null,
        private readonly string $targetName = '',
        private readonly array $targetMatchNames = [],
    ) {
    }

    /**
     * Sources of an NPC's feelings toward another NPC. Its diaries and thoughts count when they name the target by one
     * of its full names ($targetMatchNames, from NpcSentimentDAO::findMatchNames()); the player's name is still
     * written for the generic words.
     *
     * @param list<string> $targetMatchNames
     */
    public static function forNpc(int $characterId, string $npcName, int $targetId, string $targetName, array $targetMatchNames, string $playerName, string $playerMatchName): self
    {
        return new self($characterId, $npcName, $playerName, $playerMatchName, $targetId, $targetName, $targetMatchNames);
    }

    /**
     * The display name of the NPC whose feelings are read.
     */
    public function npcName(): string
    {
        return $this->npcName;
    }

    /**
     * The display name of the target.
     */
    public function targetName(): string
    {
        return $this->targetId === null ? $this->playerName : $this->targetName;
    }

    /**
     * Tells whether a side of an event (a character ID or 'player') is the target.
     */
    private function isTarget(int|string|null $side): bool
    {
        return $this->targetId === null ? $side === 'player' : $side === $this->targetId;
    }

    /**
     * Returns the items in time order, each with its cursor, stopping before the first unsettled chain.
     *
     * @param list<array<string, mixed>> $events Rows of ContextEventDAO::findSentimentSources(), oldest first.
     * @param list<array<string, mixed>> $diaries Rows of RequestedDiaryDAO::findWrittenAfter(), oldest first.
     * @return list<array<string, mixed>>
     */
    public function items(array $events, array $diaries, int $now): array
    {
        $chains = [];
        $items = [];
        foreach ($events as $index => $row) {
            $kind = $this->kindOf($row);
            if ($kind === 'line') {
                $lines = $row['event_type'] === 'bgl.conversation' ? $this->talkLines($row) : array_filter([$this->line($row)]);
                if ($lines === []) {
                    continue;
                }
                $chainKey = $row['event_type'] === 'bgl.conversation' ? 'event:' . $row['id'] : ($row['chain_id'] ?? ('event:' . $row['id']));
                if (!isset($chains[$chainKey])) {
                    $chains[$chainKey] = count($items);
                    $items[] = ['kind' => 'chain', 'lines' => [], 'events' => []];
                }
                $item = &$items[$chains[$chainKey]];
                array_push($item['lines'], ...$lines);
                $item['events'][] = $row;
                unset($item);
                continue;
            }
            $item = match ($kind) {
                'thought' => $this->thought($row),
                'combat' => $this->combat($row),
                'transfer' => $this->transfer($row),
                default => null,
            };
            $items[] = $item ?? ['kind' => 'skip'];
            $items[array_key_last($items)]['events'] = [$row];
        }

        $ordered = [];
        foreach ($items as $item) {
            $last = $item['events'][array_key_last($item['events'])];
            if ($item['kind'] === 'chain') {
                $recordedAt = strtotime((string) $last['recorded_at']);
                if ($recordedAt !== false && $now - $recordedAt < self::SETTLE_SECONDS) {
                    // Everything from this chain's first line on waits for a later run.
                    $first = $item['events'][0];
                    $ordered[] = ['kind' => 'wait', 'gamets' => (int) $first['gamets'], 'gametm' => (int) $first['gametm'], 'order' => (int) $first['id']];
                    break;
                }
            }
            $ordered[] = $item + [
                'gamets' => (int) $last['gamets'],
                'gametm' => (int) $last['gametm'],
                'order' => (int) $last['id'],
                'cursor' => ['type' => 'event', 'id' => (int) $last['id'], 'gamets' => (int) $last['gamets'], 'gametm' => (int) $last['gametm']],
            ];
        }
        foreach ($diaries as $diary) {
            $ordered[] = [
                'kind' => $this->mentionsTarget($diary['text']) ? 'reflection' : 'skip',
                'thought' => false,
                'text' => $this->named(trim($diary['text'])),
                'gamets' => $diary['gamets'],
                'gametm' => $diary['gametm'],
                'order' => $diary['id'],
                'id' => $diary['id'],
                'cursor' => ['type' => 'diary', 'id' => $diary['id'], 'gamets' => $diary['gamets'], 'gametm' => $diary['gametm']],
            ];
        }
        // Events and diaries merged on game time; at the same time an event comes first.
        usort($ordered, static fn (array $a, array $b): int => [$a['gamets'], $a['gametm'], isset($a['cursor']) && $a['cursor']['type'] === 'diary', $a['order']]
            <=> [$b['gamets'], $b['gametm'], isset($b['cursor']) && $b['cursor']['type'] === 'diary', $b['order']]);
        $result = [];
        foreach ($ordered as $item) {
            if ($item['kind'] === 'wait') {
                break;
            }
            unset($item['events'], $item['order']);
            $result[] = $item;
        }

        return $result;
    }

    /**
     * Returns the chain item's evaluation input: the NPC's lines to the target, combined, and the other lines.
     *
     * @param array<string, mixed> $item
     * @return array{text: string, history: list<array<string, mixed>>, mood: ?string, intensity: ?string, context: string}|null
     */
    public static function chainInput(array $item): ?array
    {
        $evaluated = array_values(array_filter($item['lines'], static fn (array $line): bool => $line['to_target'] && $line['by_npc']));
        if ($evaluated === []) {
            return null;
        }
        $history = [];
        foreach ($item['lines'] as $line) {
            if (!($line['to_target'] && $line['by_npc'])) {
                $history[] = ['speaker' => $line['speaker'], 'listener' => $line['listener'], 'text' => $line['text'], 'mood' => $line['mood']]
                    + (($line['voice'] ?? false) ? ['speech_recognition' => true] : []);
            }
        }
        $mood = null;
        $intensity = null;
        foreach ($evaluated as $line) {
            if ($line['mood'] !== null) {
                $mood = $line['mood'];
                $intensity = $line['intensity'];
            }
        }
        $contexts = array_values(array_unique(array_column($evaluated, 'context')));

        return [
            'text' => implode("\n", array_column($evaluated, 'text')),
            'history' => array_slice($history, -self::CHAIN_CONTEXT_LINES),
            'mood' => $mood,
            'intensity' => $intensity,
            'context' => implode(' ', $contexts),
        ];
    }

    /**
     * Tells which item a row becomes.
     *
     * @param array<string, mixed> $row
     */
    private function kindOf(array $row): string
    {
        return match ($row['event_type']) {
            'dialogue', 'menu_dialogue', 'bgl.conversation' => 'line',
            'bgl.thought' => 'thought',
            'npc.action' => match ($row['payload']['action'] ?? null) {
                'combat_start' => 'combat',
                PhysicalFact::ITEMS_TRANSFERRED => 'transfer',
                default => 'skip',
            },
            default => 'skip',
        };
    }

    /**
     * A spoken line with its sides, or null for an empty line or a menu topic token.
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>|null
     */
    private function line(array $row): ?array
    {
        $payload = $row['payload'];
        $text = trim((string) ($payload['text'] ?? ''));
        if ($text === '' || ($row['event_type'] === 'menu_dialogue' && preg_match('/\A[A-Z0-9_]+\z/', $text) === 1)) {
            return null;
        }
        $speaker = $this->side($row['characters_present'], 'speaker');
        $listener = $this->side($row['characters_present'], 'listener');
        $mood = trim((string) ($payload['mood'] ?? ''));
        $topic = trim((string) ($payload['topic'] ?? ''));

        return [
            'speaker' => $this->named(trim((string) ($payload['speaker_name'] ?? ''))) ?: $this->nameOf($speaker),
            'listener' => $this->named(trim((string) ($payload['listener_name'] ?? ''))) ?: $this->nameOf($listener),
            'text' => $this->named($text),
            'mood' => $mood === '' ? null : $mood,
            'intensity' => $mood !== '' && isset($payload['emotion_intensity']) ? (string) $payload['emotion_intensity'] : null,
            'by_npc' => $speaker === $this->characterId,
            'to_target' => $this->isTarget($listener),
            'voice' => ($payload['input_mode'] ?? null) === 'voice',
            'context' => match ($row['event_type']) {
                'menu_dialogue' => 'Real in-game menu dialogue' . ($topic === '' ? '.' : ' (topic: ' . $topic . ').'),
                'bgl.conversation' => 'Real NPC-to-NPC conversation.',
                default => 'Real in-game dialogue.',
            },
            'gamets' => (int) $row['gamets'],
        ];
    }

    /**
     * The lines of a background conversation from its stored talk: who said each one is matched by name to the two
     * NPCs (the partner by its stored name, else the NPC the talk was run for), and each speaks to the other.
     *
     * @param array<string, mixed> $row
     * @return list<array<string, mixed>>
     */
    private function talkLines(array $row): array
    {
        $talk = is_array($row['bgl'] ?? null) ? $row['bgl'] : null;
        $first = is_int($talk['character_id'] ?? null) ? $talk['character_id'] : null;
        if ($first === null || !is_array($talk['lines'] ?? null)) {
            return [];
        }
        $partner = is_int($talk['partner_character_id'] ?? null) ? $talk['partner_character_id'] : null;
        $partnerName = mb_strtolower(trim((string) ($talk['partner_name'] ?? '')));
        $lines = [];
        foreach ($talk['lines'] as $line) {
            $text = is_array($line) ? trim((string) ($line['text'] ?? '')) : '';
            $name = is_array($line) ? trim((string) ($line['speaker'] ?? '')) : '';
            if ($text === '' || $name === '') {
                continue;
            }
            $byPartner = $partnerName !== '' && mb_strtolower($name) === $partnerName;
            [$speaker, $listener] = $byPartner ? [$partner, $first] : [$first, $partner];
            $lines[] = [
                'speaker' => $this->named($name),
                'listener' => $byPartner ? $this->nameOf($first) : trim((string) ($talk['partner_name'] ?? '')),
                'text' => $this->named($text),
                'mood' => null,
                'intensity' => null,
                'by_npc' => $speaker === $this->characterId,
                'to_target' => $listener !== null && $this->isTarget($listener),
                'voice' => false,
                'context' => 'Real NPC-to-NPC conversation.',
                'gamets' => (int) $row['gamets'],
            ];
        }

        return $lines;
    }

    /**
     * A thought that names the target, else a skipped item.
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>|null
     */
    private function thought(array $row): ?array
    {
        $text = trim((string) ($row['payload']['text'] ?? ''));
        if ($text === '' || $this->side($row['characters_present'], 'actor') !== $this->characterId || !$this->mentionsTarget($text)) {
            return null;
        }

        return ['kind' => 'reflection', 'thought' => true, 'text' => $this->named($text), 'id' => (int) $row['id']];
    }

    /**
     * A combat start by the NPC against the target, else null.
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>|null
     */
    private function combat(array $row): ?array
    {
        if ($this->side($row['characters_present'], 'actor') !== $this->characterId
            || !$this->isTarget($this->side($row['characters_present'], 'target'))) {
            return null;
        }

        return ['kind' => 'combat', 'id' => (int) $row['id']];
    }

    /**
     * A trade or gold transfer between the NPC and the target, else null.
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>|null
     */
    private function transfer(array $row): ?array
    {
        $actor = $this->side($row['characters_present'], 'actor');
        $target = $this->side($row['characters_present'], 'target');
        if (!(($actor === $this->characterId && $this->isTarget($target)) || ($this->isTarget($actor) && $target === $this->characterId))) {
            return null;
        }
        $payload = $row['payload'];
        $gold = 0;
        foreach (is_array($payload['items'] ?? null) ? $payload['items'] : [] as $item) {
            if (is_array($item) && ($item['form_id'] ?? null) === PhysicalFact::GOLD_FORM_ID) {
                $gold += max(1, (int) ($item['count'] ?? 1));
            }
        }
        $trade = ($payload['trade'] ?? false) === true;
        if (!$trade && $gold === 0) {
            return null;
        }
        $giver = ($payload['direction'] ?? null) === PhysicalFact::TAKE ? $target : $actor;
        $other = $this->targetName();
        $from = $this->isTarget($giver) ? $other : $this->npcName;
        $to = $this->isTarget($giver) ? $this->npcName : $other;
        $evidence = $trade
            ? sprintf('Recorded items_transferred event #%d records a trade between %s and %s.', $row['id'], $this->npcName, $other)
            : sprintf('Recorded items_transferred event #%d records a transfer of %d Gold from %s to %s.', $row['id'], $gold, $from, $to);

        return ['kind' => 'transfer', 'id' => (int) $row['id'], 'evidence' => $evidence];
    }

    /**
     * The character ID of the only entry with a role, 'player' for the player, or null when none or several.
     *
     * @param list<array<string, mixed>> $present
     */
    private function side(array $present, string $role): int|string|null
    {
        $found = [];
        foreach ($present as $entry) {
            if (!is_array($entry) || ($entry['role'] ?? null) !== $role) {
                continue;
            }
            if (!empty($entry['player'])) {
                $found[] = 'player';
            } elseif (is_int($entry['character_id'] ?? null)) {
                $found[] = $entry['character_id'];
            }
        }

        return count($found) === 1 ? $found[0] : null;
    }

    /**
     * A display name for a side of a line.
     */
    private function nameOf(int|string|null $side): string
    {
        return match (true) {
            $side === 'player' => $this->playerName,
            $side === $this->characterId => $this->npcName,
            $this->targetId !== null && $side === $this->targetId => $this->targetName,
            default => 'Someone',
        };
    }

    /**
     * Writes the player's name for the generic words, as CHIM does in prompts (PlayerName::substitute()).
     */
    private function named(string $text): string
    {
        return PlayerName::substituteWith($text, $this->playerMatchName);
    }

    /**
     * Tells whether a private text names the target: for the player see mentionsPlayer(); another NPC only by one of
     * its full names, as a whole word sequence and compared without case.
     */
    private function mentionsTarget(string $text): bool
    {
        if ($this->targetId === null) {
            return $this->mentionsPlayer($text);
        }
        foreach ($this->targetMatchNames as $name) {
            if (self::namesWord($text, $name)) {
                return true;
            }
        }

        return false;
    }

    /**
     * Tells whether a text holds a name as whole words, compared without case.
     */
    private static function namesWord(string $text, string $name): bool
    {
        return $name !== '' && preg_match('/(?<![\p{L}\p{N}])' . preg_quote($name, '/') . '(?![\p{L}\p{N}])/iu', $text) === 1;
    }

    /**
     * Tells whether a private text names the player: the generic words, the full name or its first word.
     */
    private function mentionsPlayer(string $text): bool
    {
        if (preg_match(PlayerName::GENERIC_WORDS, $text) === 1) {
            return true;
        }
        if ($this->playerMatchName === '') {
            return false;
        }
        $names = [$this->playerMatchName];
        $first = preg_split('/\s+/u', $this->playerMatchName)[0] ?? '';
        if (mb_strlen($first) >= 3 && $first !== $this->playerMatchName) {
            $names[] = $first;
        }
        foreach ($names as $name) {
            if (self::namesWord($text, $name)) {
                return true;
            }
        }

        return false;
    }
}
