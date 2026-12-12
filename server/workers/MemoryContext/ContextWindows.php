<?php

/**
 * Splits a run of context events into the windows that become long-term memories.
 *
 * The split depends only on the events, so the same events always give the
 * same windows, which is what lets the worker resume and repeat safely. A new
 * segment starts at every location change, when the game-time bucket changes,
 * when the segment would grow past the token limit, or when a conversation
 * ends: a spoken line after a quiet gap, or a spoken line between NPCs none of
 * whom spoke or listened in the segment so far. With a quiet gap set, a bucket
 * change does not cut a conversation that is still going on. Segments with fewer
 * events than the minimum are joined with the next ones. A window is closed,
 * and can be summarized, only when the next segment has already started and
 * its last event is old enough that no late event can still belong to it.
 */
declare(strict_types=1);

namespace Chim\Workers\MemoryContext;

final class ContextWindows
{
    // The lines of a conversation with the player; barks and Background Life talk do not start or end one.
    private const SPOKEN_TYPES = ['dialogue', 'menu_dialogue'];
    // Spoken lines that let a window close below the minimum when its conversation has ended: one exchange.
    private const MIN_CONVERSATION_LINES = 2;

    /**
     * Keeps the settings of the split.
     *
     * @param int $bucketGamets Length of a time bucket, in gamets.
     * @param int $minEvents Fewest events a window may have.
     * @param int $settleGamets How long a window must have ended before the newest event.
     * @param int $maxTokens Largest estimated size of a segment.
     * @param int $quietGamets Silence after which the next spoken line starts a new conversation; 0 keeps conversations together.
     */
    public function __construct(
        private readonly int $bucketGamets,
        private readonly int $minEvents,
        private readonly int $settleGamets,
        private readonly int $maxTokens,
        private readonly int $quietGamets = 0
    ) {
    }

    /**
     * Returns the closed windows, in order, as lists of positions in $events.
     *
     * @param array<int, array{type: string, gamets: int, tokens: int, talkers?: list<int>}> $events Events in timeline order;
     *     talkers are the NPCs who spoke or listened in a spoken line.
     * @param int $latestGamets Game time of the newest event of the playthrough.
     * @return array<int, array<int, int>>
     */
    public function closed(array $events, int $latestGamets): array
    {
        $events = array_values($events);
        $windows = [];
        $window = [];
        foreach ($this->segments($events) as [$segment, $afterConversation]) {
            // A window is complete with enough events, or, when a conversation just ended, with one whole exchange.
            if (count($window) >= $this->minEvents
                || ($afterConversation && $this->spokenLines($events, $window) >= self::MIN_CONVERSATION_LINES)) {
                // A following segment exists, so nothing can be added to it.
                $windows[] = $window;
                $window = [];
            }
            $window = [...$window, ...$segment];
        }

        $closed = [];
        foreach ($windows as $positions) {
            if ($events[end($positions)]['gamets'] > $latestGamets - $this->settleGamets) {
                break;
            }
            $closed[] = $positions;
        }

        return $closed;
    }

    /**
     * Cuts the events into segments at location changes, bucket changes, the token limit and conversation ends.
     *
     * Each segment comes with whether it started because the conversation before it ended.
     *
     * @param array<int, array{type: string, gamets: int, tokens: int, talkers?: list<int>}> $events
     * @return list<array{0: list<int>, 1: bool}>
     */
    private function segments(array $events): array
    {
        $segments = [];
        $segment = [];
        $tokens = 0;
        $bucket = null;
        // The last spoken line of the segment, and the NPCs who spoke or listened in it.
        $lastSpoken = null;
        $talkers = [];
        $afterConversation = false;
        foreach ($events as $position => $event) {
            $eventBucket = intdiv($event['gamets'], $this->bucketGamets);
            $spoken = in_array($event['type'], self::SPOKEN_TYPES, true);
            $eventTalkers = $event['talkers'] ?? [];
            // A conversation still going on is not cut at a bucket change; a quiet gap or new people end it instead.
            $talking = $this->quietGamets > 0 && $lastSpoken !== null && $event['gamets'] - $lastSpoken < $this->quietGamets;
            $conversationEnds = $segment !== [] && $spoken && $this->endsConversation($event['gamets'], $eventTalkers, $lastSpoken, $talkers);
            $startsNew = $segment !== [] && (
                $event['type'] === 'location'
                || ($eventBucket !== $bucket && !$talking)
                || $tokens + $event['tokens'] > $this->maxTokens
                || $conversationEnds
            );
            if ($startsNew) {
                $segments[] = [$segment, $afterConversation];
                $afterConversation = $conversationEnds;
                $segment = [];
                $tokens = 0;
                $lastSpoken = null;
                $talkers = [];
            }
            $segment[] = $position;
            $tokens += $event['tokens'];
            $bucket = $eventBucket;
            if ($spoken) {
                $lastSpoken = $event['gamets'];
                $talkers = [...$talkers, ...$eventTalkers];
            }
        }
        if ($segment !== []) {
            $segments[] = [$segment, $afterConversation];
        }

        return $segments;
    }

    /**
     * Tells whether a spoken line starts a new conversation: after a quiet gap, or between NPCs new to the segment.
     *
     * Without $quietGamets nothing ends a conversation. A line with no NPC
     * speaking or listening (the player alone) never ends one by its people.
     *
     * @param list<int> $eventTalkers
     * @param list<int> $talkers NPCs who spoke or listened in the segment so far.
     */
    private function endsConversation(int $gamets, array $eventTalkers, ?int $lastSpoken, array $talkers): bool
    {
        if ($this->quietGamets <= 0 || $lastSpoken === null) {
            return false;
        }
        if ($gamets - $lastSpoken >= $this->quietGamets) {
            return true;
        }

        return $eventTalkers !== [] && $talkers !== [] && array_intersect($eventTalkers, $talkers) === [];
    }

    /**
     * Counts the spoken lines among the given positions.
     *
     * @param array<int, array{type: string, gamets: int, tokens: int}> $events
     * @param list<int> $positions
     */
    private function spokenLines(array $events, array $positions): int
    {
        return count(array_filter($positions, static fn (int $position): bool => in_array($events[$position]['type'], self::SPOKEN_TYPES, true)));
    }
}
