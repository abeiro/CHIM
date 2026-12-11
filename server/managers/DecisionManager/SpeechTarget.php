<?php

/** Binds one short transcript to exact IDs offered by the game for that take. */
declare(strict_types=1);

namespace Chim\Managers\DecisionManager;

use Chim\Drivers\Llm\Drivers\JevDecisionsDriver;
use Closure;
use InvalidArgumentException;

final class SpeechTarget
{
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
     * Returns the offered ID of the one candidate the transcript addresses by name, or null.
     *
     * Only a name used to address someone counts: "Lydia, wait here", "Lydia!", "Hey Lydia, wait here"
     * and "Hey Lydia wait here" name Lydia; "Lydia is coming with us" does not. The candidate's full name or
     * its first word (at least MIN_FIRST_NAME_LETTERS letters) must open the transcript, directly followed
     * by punctuation or the end, or come right after an opener. When no candidate or more than one
     * matches, the answer is null and the usual routing applies. No provider is asked.
     */
    public static function namedAtStart(array $input): ?string
    {
        $openers = implode('|', array_map(static fn (string $opener): string => preg_quote($opener, '/'), self::NAME_OPENERS));
        $matches = [];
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
                    $matches[$candidate['id']] = true;
                    break;
                }
            }
        }

        return count($matches) === 1 ? array_key_first($matches) : null;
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
        $answer = $ask(new ChoiceQuestion(
            purpose: 'speech.target',
            instruction: 'Choose the NPC the player is clearly speaking to. Choose none if the line has no clear addressee. Proximity alone does not establish an addressee.',
            context: ['transcript' => $input['text'], 'candidates' => $context],
            options: $options,
            fallback: ChoiceQuestion::NONE,
            allowNone: true,
            timeoutMs: min($timeoutMs, self::MAX_TIMEOUT_MS),
            cancelWhen: $cancelWhen,
            noneDescription: 'The line has no single clear addressee.',
        ));

        return $answer->isFromModel() ? ($offered[$answer->chosen] ?? null) : null;
    }
}
