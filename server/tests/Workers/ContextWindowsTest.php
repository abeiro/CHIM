<?php

/**
 * Tests how context events are split into the windows that become long-term memories.
 */
declare(strict_types=1);

namespace Chim\Tests\Workers;

use Chim\Workers\MemoryContext\ContextWindows;
use PHPUnit\Framework\TestCase;

final class ContextWindowsTest extends TestCase
{
    /**
     * A window closes when the next time bucket has started and it ended long enough ago; the last one stays open.
     */
    public function testWindowsCloseAtBucketChangesAndStayOpenAtTheEnd(): void
    {
        $events = [...$this->events(1000, 3), ...$this->events(2000, 3), ...$this->events(3000, 3)];
        $windows = new ContextWindows(1000, 2, 100, 1000);

        $this->assertSame([[0, 1, 2], [3, 4, 5]], $windows->closed($events, 3002));
    }

    /**
     * A window that ended too recently is not closed yet, nor is any window after it.
     */
    public function testRecentWindowsWaitForTheSettleTime(): void
    {
        $events = [...$this->events(1000, 3), ...$this->events(2000, 3), ...$this->events(3000, 3)];
        $windows = new ContextWindows(1000, 2, 1700, 1000);

        $this->assertSame([[0, 1, 2]], $windows->closed($events, 3600));
    }

    /**
     * A location change starts a new window even inside the same time bucket.
     */
    public function testLocationChangeStartsANewWindow(): void
    {
        $events = [...$this->events(1000, 2), ['type' => 'location', 'gamets' => 1003, 'tokens' => 1], ...$this->events(1004, 2)];
        $windows = new ContextWindows(100000, 2, 0, 1000);

        $this->assertSame([[0, 1]], $windows->closed($events, 1010));
    }

    /**
     * Segments shorter than the minimum are joined with the following ones.
     */
    public function testShortSegmentsAreJoined(): void
    {
        $events = [...$this->events(1000, 1), ...$this->events(2000, 1), ...$this->events(3000, 2), ...$this->events(4000, 1)];
        $windows = new ContextWindows(1000, 3, 0, 1000);

        $this->assertSame([[0, 1, 2, 3]], $windows->closed($events, 4000));
    }

    /**
     * A segment never grows past the token limit.
     */
    public function testTokenLimitSplitsSegments(): void
    {
        $events = $this->events(1000, 6, 40);
        $windows = new ContextWindows(100000, 1, 0, 100);

        $this->assertSame([[0, 1], [2, 3]], $windows->closed($events, 1005));
    }

    /**
     * A spoken line after the quiet gap starts a new conversation, so the one before closes inside the same bucket.
     */
    public function testQuietGapEndsAConversation(): void
    {
        $events = [...$this->events(1000, 2), ...$this->events(1500, 2)];

        $this->assertSame([[0, 1]], (new ContextWindows(100000, 2, 0, 1000, 300))->closed($events, 1501));
        $this->assertSame([], (new ContextWindows(100000, 2, 0, 1000))->closed($events, 1501), 'Without a quiet gap nothing ends it.');
    }

    /**
     * A line between NPCs new to the segment starts a new conversation; one that shares a talker, or names none, does not.
     */
    public function testNewTalkersEndAConversation(): void
    {
        $line = static fn (int $gamets, array $talkers): array => ['type' => 'dialogue', 'gamets' => $gamets, 'tokens' => 10, 'talkers' => $talkers];
        $events = [
            $line(1000, [7]), $line(1001, [7]),
            // Lydia joins Belethor's conversation, and the player speaks to nobody: still one conversation.
            $line(1002, [7, 9]), $line(1003, []),
            // Ysolda alone: a new conversation.
            $line(1004, [11]), $line(1005, [11]),
        ];

        $this->assertSame([[0, 1, 2, 3]], (new ContextWindows(100000, 2, 0, 1000, 300))->closed($events, 1006));
    }

    /**
     * With conversations on, a bucket change does not cut a conversation still going, and a whole short exchange closes alone.
     */
    public function testBucketChangeKeepsAConversationWhole(): void
    {
        $line = static fn (int $gamets, array $talkers): array => ['type' => 'dialogue', 'gamets' => $gamets, 'tokens' => 10, 'talkers' => $talkers];
        // Belethor's two lines straddle the bucket change at 1000; Ysolda, new to it, starts the next conversation.
        $events = [$line(990, [7]), $line(1010, [7]), $line(1020, [11]), $line(1030, [11])];

        $this->assertSame([[0, 1]], (new ContextWindows(1000, 5, 0, 1000, 300))->closed($events, 1031));
        $this->assertSame([], (new ContextWindows(1000, 5, 0, 1000))->closed($events, 1031), 'Without conversations the minimum still applies.');
    }

    /**
     * The same events always give the same windows.
     */
    public function testSplitIsDeterministic(): void
    {
        $events = [...$this->events(1000, 4), ...$this->events(2000, 4), ...$this->events(3000, 1)];
        $windows = new ContextWindows(1000, 2, 0, 1000);

        $this->assertSame($windows->closed($events, 3000), $windows->closed($events, 3000));
    }

    /**
     * Builds consecutive dialogue events starting at a game time.
     *
     * @return array<int, array{type: string, gamets: int, tokens: int}>
     */
    private function events(int $fromGamets, int $count, int $tokens = 10): array
    {
        $events = [];
        for ($index = 0; $index < $count; $index++) {
            $events[] = ['type' => 'dialogue', 'gamets' => $fromGamets + $index, 'tokens' => $tokens];
        }

        return $events;
    }
}
