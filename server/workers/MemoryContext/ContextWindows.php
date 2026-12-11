<?php

/**
 * Splits a run of context events into the windows that become long-term memories.
 *
 * The split depends only on the events, so the same events always give the
 * same windows, which is what lets the worker resume and repeat safely. A new
 * segment starts at every location change, when the game-time bucket changes,
 * or when the segment would grow past the token limit. Segments with fewer
 * events than the minimum are joined with the next ones. A window is closed,
 * and can be summarized, only when the next segment has already started and
 * its last event is old enough that no late event can still belong to it.
 */
declare(strict_types=1);

namespace Chevo\Workers\MemoryContext;

final class ContextWindows
{
    /**
     * Keeps the settings of the split.
     *
     * @param int $bucketGamets Length of a time bucket, in gamets.
     * @param int $minEvents Fewest events a window may have.
     * @param int $settleGamets How long a window must have ended before the newest event.
     * @param int $maxTokens Largest estimated size of a segment.
     */
    public function __construct(
        private readonly int $bucketGamets,
        private readonly int $minEvents,
        private readonly int $settleGamets,
        private readonly int $maxTokens
    ) {
    }

    /**
     * Returns the closed windows, in order, as lists of positions in $events.
     *
     * @param array<int, array{type: string, gamets: int, tokens: int}> $events Events in timeline order.
     * @param int $latestGamets Game time of the newest event of the playthrough.
     * @return array<int, array<int, int>>
     */
    public function closed(array $events, int $latestGamets): array
    {
        $events = array_values($events);
        $windows = [];
        $window = [];
        foreach ($this->segments($events) as $segment) {
            if (count($window) >= $this->minEvents) {
                // The window is complete and a following segment exists, so nothing can be added to it.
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
     * Cuts the events into segments at location changes, bucket changes, and the token limit.
     *
     * @param array<int, array{type: string, gamets: int, tokens: int}> $events
     * @return array<int, array<int, int>>
     */
    private function segments(array $events): array
    {
        $segments = [];
        $segment = [];
        $tokens = 0;
        $bucket = null;
        foreach ($events as $position => $event) {
            $eventBucket = intdiv($event['gamets'], $this->bucketGamets);
            $startsNew = $segment !== [] && (
                $event['type'] === 'location'
                || $eventBucket !== $bucket
                || $tokens + $event['tokens'] > $this->maxTokens
            );
            if ($startsNew) {
                $segments[] = $segment;
                $segment = [];
                $tokens = 0;
            }
            $segment[] = $position;
            $tokens += $event['tokens'];
            $bucket = $eventBucket;
        }
        if ($segment !== []) {
            $segments[] = $segment;
        }

        return $segments;
    }
}
