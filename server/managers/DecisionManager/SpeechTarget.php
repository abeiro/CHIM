<?php

/** Binds one short transcript to exact IDs offered by the game for that take. */
declare(strict_types=1);

namespace Chim\Managers\DecisionManager;

use Chim\Drivers\Llm\Drivers\JevDecisionsDriver;
use Closure;
use InvalidArgumentException;

final class SpeechTarget
{
    public const AMBIGUOUS = 'ambiguous';
    public const MAX_BODY_BYTES = 4096;
    public const MAX_TIMEOUT_MS = TypedChoice::TIMEOUT_MS;

    /** Rejects requests outside the pilot's closed, bounded wire format. */
    public static function parse(string $body): array
    {
        if (strlen($body) > self::MAX_BODY_BYTES) {
            throw new InvalidArgumentException('Voice targeting request is too large.');
        }
        $input = json_decode($body, true, 8, JSON_THROW_ON_ERROR);
        if (!is_array($input) || count($input) !== 4 || JevDecisionsDriver::hasDuplicateKey($body)) {
            throw new InvalidArgumentException('Invalid voice targeting request.');
        }
        foreach (['playthrough_id', 'session_id'] as $key) {
            if (!is_string($input[$key] ?? null) ||
                preg_match('/\A[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\z/', $input[$key]) !== 1) {
                throw new InvalidArgumentException('Invalid voice targeting session.');
            }
        }
        $text = $input['text'] ?? null;
        $candidates = $input['candidates'] ?? null;
        if (!is_string($text) || trim($text) === '' || strlen($text) > 600 ||
            preg_match('/[\x00-\x08\x0B\x0C\x0E-\x1F\x7F]/', $text) !== 0 ||
            !is_array($candidates) || !array_is_list($candidates) || count($candidates) < 2 || count($candidates) > 8) {
            throw new InvalidArgumentException('Invalid voice targeting input.');
        }
        $seen = [];
        foreach ($candidates as $candidate) {
            $id = $candidate['id'] ?? null;
            $name = $candidate['name'] ?? null;
            $distance = $candidate['distance'] ?? null;
            if (!is_array($candidate) || count($candidate) !== 3 ||
                !is_string($id) || preg_match('/\A[0-9A-F]{8}\z/', $id) !== 1 ||
                $id === '00000000' || $id === '00000014' || isset($seen[$id]) ||
                !is_string($name) || trim($name) === '' || strlen($name) > 96 || preg_match('/\p{Cc}/u', $name) !== 0 ||
                (!is_int($distance) && !is_float($distance)) || !is_finite((float) $distance) || $distance < 0) {
                throw new InvalidArgumentException('Invalid voice targeting candidate.');
            }
            $seen[$id] = true;
        }

        return $input;
    }

    // Short openers allowed before the name: "Hey Lydia, ...". Matched as whole words after normalising.
    private const NAME_OPENERS = ['hey', 'hi', 'hello', 'oi', 'okay', 'ok', 'excuse me', 'listen', 'look'];
    // A first name shorter than this is not matched on its own ("Bo" would match too many words).
    private const MIN_FIRST_NAME_LETTERS = 3;

    /**
     * Returns candidate IDs so the caller can distinguish an ambiguous name from no name.
     *
     * Only a name used to address someone counts: "Lydia, wait here", "Lydia!", "Hey Lydia, wait here"
     * and "Hey Lydia wait here" name Lydia; "Lydia is coming with us" does not. The candidate's full name or
     * its first word (at least MIN_FIRST_NAME_LETTERS letters) must open the transcript, directly followed
     * by punctuation or the end, or come right after an opener. Exact names always take precedence.
     */
    public static function candidatesNamedAtStart(array $input): array {
        $openers = implode('|', array_map(static fn (string $opener): string => preg_quote($opener, '/'), self::NAME_OPENERS));
        $matches = [];
        $fullNames = [];
        foreach ($input['candidates'] as $candidate) {
            // The name as written ("J'zargo", "Jarl Balgruuf the Greater"), so apostrophes and hyphens still match.
            $words = preg_split('/\s+/u', trim($candidate['name']), -1, PREG_SPLIT_NO_EMPTY) ?: [];
            $forms = [implode(' ', $words)];
            if (count($words) > 1 && mb_strlen(self::normalizeWords($words[0]), 'UTF-8') >= self::MIN_FIRST_NAME_LETTERS) {
                $forms[] = $words[0];
            }
            foreach (array_unique(array_filter($forms)) as $form) {
                $pattern = implode('\s+', array_map(static fn (string $word): string => preg_quote($word, '/'), explode(' ', $form)));
                $vocative = '/\A\s*(?:' . $pattern . '\s*(?:[,!?.:;]|\z)|(?:' . $openers . ')[\s,!]+' . $pattern . '(?=[\s,!?.:;]|\z))/iu';
                if (preg_match($vocative, $input['text']) === 1) {
                    if (str_contains($form, ' ')) {
                        $fullNames[] = $candidate['id'];
                    }
                    $matches[] = $candidate['id'];
                    break;
                }
            }
        }

        if ($fullNames !== []) {
            return $fullNames;
        }

        // Join a split address only before a pause. STT can repeat the boundary sound ("Gor Rags").
        $split = '/\A\s*(?:(?i:' . $openers . ')[\s,!]+)?([a-zA-Z]{2,16})\s+([a-zA-Z]{2,16})\s*(?:[,!?.:;]|\z)/u';
        // A greeting can replace the pause after a name in an unpunctuated transcript.
        $greeting = '/\A\s*(?i:' . $openers . ')[\s,!]+([a-zA-Z]{5,32})(?=[\s,!?.:;]|\z)/u';
        $address = '/\A\s*([a-zA-Z]{5,32})\s*(?:[,!?.:;]|\z)/u';
        // A greeting can make the first fragment look like a complete name. Check both words up to the pause first.
        if (preg_match($split, $input['text'], $heard) && !in_array(strtolower($heard[1]), self::NAME_OPENERS, true)) {
            $left = strtolower($heard[1]);
            $right = strtolower($heard[2]);
            // A silent e can separate the repeated sound, as in "Gore Rags".
            if (str_ends_with($left, $right[0] . 'e')) {
                $left = substr($left, 0, -1);
            }
            $spoken = $left . (str_ends_with($left, $right[0]) ? substr($right, 1) : $right);
            $joined = self::phoneticMatches($input['candidates'], $spoken);
            if ($joined !== []) {
                return $joined;
            }
        }
        if ($matches !== []) {
            return $matches;
        }
        if (preg_match($greeting, $input['text'], $heard) || preg_match($address, $input['text'], $heard)) {
            return self::phoneticMatches($input['candidates'], strtolower($heard[1]));
        }

        return [];
    }

    /** Keep competing candidates for clarification, whether the name was spoken in one piece or two. */
    private static function phoneticMatches(array $candidates, string $spoken): array {
        $matches = [];
        // Sound alone is too broad. Require close spelling too, and keep every plausible rival.
        if (in_array($spoken, self::NAME_OPENERS, true)) {
            return [];
        }
        // A final voiced s can be transcribed as "gs". Compare both readings so a close rival still blocks a guess.
        $voiced = str_ends_with($spoken, 'gs') ? substr($spoken, 0, -2) . 'z' : null;
        $sound = metaphone($spoken);
        $similar = [];
        foreach ($candidates as $candidate) {
            if (preg_match("/\\A\\s*([a-zA-Z'-]{4,32})(?=\\s|\\z)/u", $candidate['name'], $first) !== 1) {
                continue;
            }
            $name = strtolower(str_replace(["'", '-'], '', $first[1]));
            $length = min(strlen($name), strlen($spoken));
            if ($length < 4) {
                continue;
            }
            $distance = levenshtein($name, $spoken);
            $sameSound = $sound !== '' && metaphone($name) === $sound;
            $voicedDistance = $voiced === null ? null : levenshtein($name, $voiced);
            if ($distance <= 2 || ($sameSound && $distance === 3) || ($voicedDistance !== null && $voicedDistance <= 2)) {
                $similar[] = $candidate['id'];
            }
            // Require the same consonants and at most one changed vowel for the alternate reading.
            $softEnding = $voiced !== null && str_ends_with($name, 'z') && $voicedDistance <= 1
                && strlen($voiced) === strlen($name) && metaphone($name) === metaphone($voiced)
                && preg_replace('/[aeiou]/', '', $name) === preg_replace('/[aeiou]/', '', $voiced);
            // A short name can block a guess but cannot win one.
            if ($length >= 5 && $name[0] === $spoken[0]
                && ($softEnding || ($sameSound && $distance <= ($length >= 6 ? 2 : 1)))) {
                $matches[] = $candidate['id'];
            }
        }

        return $matches === [] ? [] : $similar;
    }

    /** Lowercases, turns punctuation into spaces and collapses spaces. */
    private static function normalizeWords(string $text): string
    {
        $text = (string) preg_replace('/[^\p{L}\p{N}\s]+/u', ' ', mb_strtolower($text, 'UTF-8'));

        return trim((string) preg_replace('/\s+/u', ' ', $text));
    }

    /** Sends only numbered candidates to the provider and maps an accepted answer back to the offered ID. */
    public static function choose(array $input, Closure $ask, int $timeoutMs, ?Closure $cancelWhen = null): ?string
    {
        $context = [];
        $options = [];
        $offered = [];
        foreach ($input['candidates'] as $index => $candidate) {
            $key = 'c' . ($index + 1);
            $offered[$key] = $candidate['id'];
            $context[$key] = ['name' => $candidate['name'], 'distance' => $candidate['distance']];
            $options[] = ['id' => $key, 'description' => 'The player is clearly addressing candidate ' . $key . '.'];
        }
        $options[] = ['id' => self::AMBIGUOUS, 'description' => 'The player addresses someone but several offered names plausibly match.'];
        $offered[self::AMBIGUOUS] = self::AMBIGUOUS;
        $answer = $ask(new ChoiceQuestion(
            purpose: 'speech.target',
            instruction: 'Choose who the player addresses by sound and meaning. Speech recognition may split or misspell names. '
                . 'A mention, quote or proximity alone is not an address. Select the competing-names option for a tie and none for ordinary undirected speech.',
            context: ['transcript' => $input['text'], 'candidates' => $context],
            options: $options,
            fallback: ChoiceQuestion::NONE,
            allowNone: true,
            timeoutMs: min($timeoutMs, self::MAX_TIMEOUT_MS),
            cancelWhen: $cancelWhen,
            noneDescription: 'No candidate is being addressed by name or other clear cue.',
        ));

        // A split vote is different from a confident "nobody". Do not redirect it to the nearest NPC.
        if ($answer->reason === ChoiceResult::REASON_LOW_CONFIDENCE) {
            return self::AMBIGUOUS;
        }

        return $answer->isFromModel() ? ($offered[$answer->chosen] ?? null) : null;
    }
}
