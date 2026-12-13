<?php

/**
 * Tests which model lines an NPC nobody spoke to may say.
 */
declare(strict_types=1);

namespace Chim\Tests\ContextManager;

use Chim\Managers\ContextManager\UnpromptedLine;
use PHPUnit\Framework\TestCase;

final class UnpromptedLineTest extends TestCase
{
    /**
     * Two short sentences are spoken, not thrown away: this rule used to silence most comments in the game.
     */
    public function testShortLinesOfTwoSentencesAreKeptAndLongOnesAreCutAtASentence(): void
    {
        foreach ([
            'That bear put up a fight. You alright over there?',
            'Good fight back there. You handle yourself well.',
            'Is that all you have?!',
        ] as $line) {
            self::assertSame($line, UnpromptedLine::fit($line, 20, 160));
        }
        self::assertSame('One two. Three four.', UnpromptedLine::fit(" One two.\nThree four. ", 20, 160));

        // 5 asked words allow 8: whole sentences are kept, and a cut never leaves only an opening word.
        self::assertSame('Stay close to me.', UnpromptedLine::fit('Stay close to me. There may be more of them in the dark ahead.', 5, 160));
        self::assertNull(UnpromptedLine::fit('Hmm... there may be many more of them in the dark ahead.', 5, 160));
        self::assertNull(UnpromptedLine::fit('There may be many more of them in the dark ahead.', 5, 160));
        self::assertSame('気をつけて。', UnpromptedLine::fit('気をつけて。この先にはまだ敵がいるかもしれない。', 5, 8));
        self::assertNull(UnpromptedLine::fit(' ... ', 20, 160));
    }
}
