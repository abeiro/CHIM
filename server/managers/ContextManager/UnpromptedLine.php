<?php

/**
 * Fits the one short line a model wrote for an NPC nobody spoke to: a post-combat, event or quest comment, a bored
 * line, a greeting or a combat bark.
 *
 * The prompts ask for one brief sentence, but models often answer with two ("Good fight back there. You handle
 * yourself well.") or run a few words over. Such a line is still what the player should hear, so it is kept, or cut
 * after the last whole sentence that fits, instead of being thrown away.
 */
declare(strict_types=1);

namespace Chim\Managers\ContextManager;

final class UnpromptedLine
{
    // A cut never leaves fewer words than this, so a leading "Hmm..." or "Well, then." is not spoken on its own.
    private const MIN_CUT_WORDS = 3;
    // How far past the length the prompt asked for a line may run before it is cut.
    private const TOLERANCE = 1.75;

    /**
     * Returns the line to speak, or null when $text holds nothing to say or no whole sentence of it fits.
     *
     * @param int $askedWords The most words the prompt asked for.
     * @param int $askedCharacters The most characters expected for that many words.
     */
    public static function fit(string $text, int $askedWords, int $askedCharacters): ?string
    {
        $text = trim((string) preg_replace('/\s+/u', ' ', $text));
        if (self::words($text) === 0) {
            return null;
        }
        $fits = static fn (string $line): bool => self::words($line) <= (int) floor($askedWords * self::TOLERANCE)
            && mb_strlen($line) <= (int) floor($askedCharacters * self::TOLERANCE);
        if ($fits($text)) {
            return $text;
        }

        // A sentence ends at its closing marks before a space, or at a wide CJK mark, which takes no space after it.
        $pieces = preg_split('/(?<=[.!?…]|[.!?…]["”’»)\x27])(?= )|(?<=[。！？])(?![。！？」』”’）])/u', $text) ?: [$text];
        $kept = '';
        foreach ($pieces as $piece) {
            if (!$fits($kept . $piece)) {
                break;
            }
            $kept .= $piece;
        }

        // Japanese and Chinese put no spaces between words, so a whole sentence there counts as one word.
        return self::words($kept) >= self::MIN_CUT_WORDS || preg_match('/[。！？]\z/u', $kept) === 1 ? trim($kept) : null;
    }

    private static function words(string $text): int
    {
        return (int) preg_match_all('/[\p{L}\p{N}]+(?:[’\x27-][\p{L}\p{N}]+)*/u', $text);
    }
}
