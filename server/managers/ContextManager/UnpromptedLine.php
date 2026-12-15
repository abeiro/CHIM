<?php

/**
 * Reads the line a model wrote for an NPC nobody spoke to: a post-combat, event or quest comment, a bored line, a
 * greeting or a combat bark.
 *
 * The prompts ask for one brief sentence, but the answer is spoken however many sentences or words it has. Only an
 * answer with nothing to say is refused.
 */
declare(strict_types=1);

namespace Chim\Managers\ContextManager;

final class UnpromptedLine
{
    /** Returns the text on one line, or null when it holds no letter or digit. */
    public static function read(string $text): ?string
    {
        $text = trim((string) preg_replace('/\s+/u', ' ', $text));

        return preg_match('/[\p{L}\p{N}]/u', $text) === 1 ? $text : null;
    }
}
