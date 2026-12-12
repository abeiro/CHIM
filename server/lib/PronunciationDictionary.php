<?php

/**
 * Rewrites the words a TTS voice says badly, such as "Jarl", into spellings it says well, such as "Yarl".
 *
 * Only the text sent to the TTS provider changes: subtitles, the dialogue
 * history and the queued payloads keep the line as it was written. TTSWrapper
 * is the one place that applies a dictionary, once per request.
 *
 * Matching follows HerikaServer's dictionary (lib/tts_pronunciation.php):
 *
 * - a rule matches whole words only, ignoring case: "Jarl" matches "jarl" and
 *   "Jarl's", never "Jarlsberg". Letters, combining marks, digits and "_" make
 *   up words, in any script;
 * - the longest rule wins where several start at the same word, so
 *   "Mehrunes Dagon" is replaced before "Dagon";
 * - the text is read once from left to right and replaced text is never read
 *   again, so a rule "A" → "B" next to a rule "B" → "C" gives "B", not "C";
 * - the spoken text is inserted exactly as written, never read as a pattern.
 *
 * Two small additions: the typographic apostrophe (’) and the plain one (')
 * are the same character in a rule, and any run of spaces in the text matches
 * the single space of a rule, so "Fus  Ro Dah" still matches "Fus Ro Dah".
 * A rule must start and end with a word character.
 *
 * The configured rules come before the built-in defaults. A global configured
 * rule replaces the default for its word, and a disabled global one
 * ("enabled": false, no scope) keeps the word as written. Optional npc_names,
 * races and oghma_tags restrict a rule the way HerikaServer does: every filled
 * dimension must match, and a more specific custom rule outranks a global one.
 * An empty speaker matches only rules with no scope.
 */
declare(strict_types=1);

namespace Chim\Lib;

use InvalidArgumentException;

final class PronunciationDictionary
{
    // Most rules a list may hold, and longest source and spoken texts, in characters, as in HerikaServer.
    public const MAX_RULES = 256;
    public const MAX_SOURCE_CHARACTERS = 120;
    public const MAX_SPOKEN_CHARACTERS = 240;

    // Longest text changed, before and after the rules; a longer one is spoken as written.
    public const MAX_TEXT_BYTES = 65536;

    // Donor caps: 32 values, and the comma-joined text stored in at most 512 bytes.
    public const MAX_SCOPE_VALUES = 32;
    public const MAX_SCOPE_JOIN_BYTES = 512;
    public const MAX_SCOPE_VALUE_BYTES = 120;
    public const MAX_TAG_BYTES = 64;

    // Custom rules outrank built-ins by this much; each filled scope dimension adds one (donor priority).
    private const CUSTOM_PRIORITY = 10;

    // The keys of one rule. Scope keys are optional and are omitted when that dimension is empty.
    private const RULE_KEYS = ['source', 'spoken', 'enabled', 'npc_names', 'races', 'oghma_tags'];

    // Splits a text into separators (even positions) and words (odd positions).
    private const WORD_PATTERN = '/([\p{L}\p{M}\p{N}_]+)/u';

    /**
     * The first 48 Skyrim pronunciations are copied unchanged from HerikaServer
     * origin/aiagent deaeba56, lib/tts_pronunciation.php
     * (chimDefaultTtsPronunciationEntries(), after its 20260901001 update that
     * removed the hyphens; "Aetherius" and "Balgruuf" were retired there).
     *
     * @var list<array{0: string, 1: string}>
     */
    public const DEFAULT_RULES = [
        ['Jorrvaskr', 'Yorvaskr'], ['Ysgramor', 'Eesgramor'], ['Aela', 'Ayeella'], ['Mjoll', 'Meeyoll'],
        ['Sovngarde', 'Sovngard'], ["Thu'um", 'Thoom'], ['Jarl', 'Yarl'], ['Brynjolf', 'Brinyolf'],
        ['Eorlund', 'Yorlund'], ['Hjaalmarch', 'Yahlmarch'], ['Njada', 'Nyahdah'], ['Skjor', 'Skeeyor'],
        ['Arngeir', 'Arngeer'], ['Dovahkiin', 'Dohvahkeen'], ['Paarthurnax', 'Parthurnax'], ['Odahviing', 'Ohdahving'],
        ['Alduin', 'Aldooin'], ['Fus Ro Dah', 'Foos Roh Dah'], ['Falkreath', 'Fallkreeth'], ['Ivarstead', 'Eyevarstead'],
        ['Kynesgrove', 'Kinesgrove'], ['Rorikstead', 'Roarikstead'], ['Saarthal', 'Sarthall'], ['Solstheim', 'Soulstime'],
        ['Skaal', 'Skahl'], ['Miraak', 'Meerack'], ['Stalhrim', 'Stahlreem'], ['Riekling', 'Reekling'],
        ['Dwemer', 'Dwehmer'], ['Draugr', 'Drawger'], ['Khajiit', 'Kahjeet'], ['Daedra', 'Daydra'],
        ['Daedric', 'Daydrick'], ['Aedra', 'Aydra'], ['Cyrodiil', 'Sirohdill'], ['Akatosh', 'Ahkahtosh'],
        ['Kynareth', 'Kinahreth'], ['Sheogorath', 'Sheeohgorath'], ['Mehrunes Dagon', 'Mehroons Daygon'], ['Hermaeus Mora', 'Hermayus Moreah'],
        ['Molag Bal', 'Moelag Ball'], ['Peryite', 'Pereyeite'], ['Vaermina', 'Vairmeenah'], ['Hircine', 'Herseen'],
        ['Psijic', 'Sighjick'], ['Volkihar', 'Volkeehar'], ['Auriel', 'Awreeel'], ['Gelebor', 'Gehlehbor'],

        // Companions, townsfolk and other characters.
        ['Faendal', 'Fayn Dahl'], ['Ulfric', 'Oolfrick'], ['Serana', 'Seh Rah Nah'], ["J'zargo", 'Juh Zargo'],
        ['Vilkas', 'Vil Kass'], ['Farkas', 'Far Kass'], ['Kodlak', 'Kode Lack'], ['Vignar', 'Vig Nar'],
        ['Uthgerd', 'Ooth Gerd'], ['Ysolda', 'Ee Soldah'], ['Belethor', 'Bell Eh Thor'], ['Nazeem', 'Nah Zeem'],
        ['Farengar', 'Fair En Gar'], ['Irileth', 'Ear Ih Leth'], ['Karliah', 'Kar Lie Ah'], ['Delphine', 'Dell Feen'],
        ['Tullius', 'Tull Ee Us'], ['Rikke', 'Rick Uh'], ['Cicero', 'Siss Eh Roh'], ['Harkon', 'Har Kon'],

        // Settlements, holds and landmarks.
        ['Whiterun', 'White Run'], ['Windhelm', 'Wind Helm'], ['Markarth', 'Mar Karth'], ['Riften', 'Rift En'],
        ['Morthal', 'Mor Thal'], ['Dawnstar', 'Dawn Star'], ['Winterhold', 'Winter Hold'], ['Riverwood', 'River Wood'],
        ['Helgen', 'Hel Gun'], ['Hrothgar', 'Hroth Gar'], ['Dragonsreach', 'Dragons Reach'], ['Blackreach', 'Black Reach'],
        ['Karthwasten', 'Karth Wast En'], ["Shor's Stone", "Shore's Stone"], ['Haafingar', 'Hah Fing Gar'], ['Eastmarch', 'East March'],
        ['Skuldafn', 'Skool Dahfn'], ['Labyrinthian', 'Lab Uh Rinth Ee An'], ['Ustengrav', 'Oos Ten Grav'], ['Ragnvald', 'Rag En Vald'],

        // Peoples, artifacts and lore.
        ['Tamriel', 'Tam Ree El'], ['Morrowind', 'Morrow Wind'], ['Elsweyr', 'Elsewhere'], ['Valenwood', 'Valen Wood'],
        ['Altmer', 'Alt Mer'], ['Dunmer', 'Dun Mer'], ['Bosmer', 'Boss Mer'], ['Orsimer', 'Or Sih Mer'],
        ['Thalmor', 'Thall Mor'], ['Falmer', 'Fal Mer'], ['Wuuthrad', 'Woo Thrad'], ['Wabbajack', 'Wab Ah Jack'],
    ];

    /**
     * @param list<array{key: string, parts: list<string>, spoken: string|null, priority: int, names: list<string>, races: list<string>, tags: list<string>}> $rules
     */
    private function __construct(private readonly array $rules)
    {
    }

    /**
     * Returns a dictionary that changes nothing.
     */
    public static function none(): self
    {
        return new self([]);
    }

    /**
     * Builds the dictionary from a list of rules as stored in a setting, optionally followed by the built-in defaults.
     *
     * The rules are checked again, since a stored value may have been written
     * by hand. Which rule speaks a word is chosen in apply(), for that speaker.
     *
     * @throws InvalidArgumentException When the rules are not valid.
     */
    public static function fromRules(mixed $rules, bool $withDefaults): self
    {
        $compiled = [];
        foreach (self::normalizeRules($rules) as $rule) {
            $compiled[] = self::compile($rule, builtin: false);
        }
        if ($withDefaults) {
            foreach (self::DEFAULT_RULES as [$source, $spoken]) {
                $compiled[] = self::compile(['source' => $source, 'spoken' => $spoken, 'enabled' => true], builtin: true);
            }
        }
        $compiled = array_values(array_filter($compiled));

        return new self($compiled);
    }

    /**
     * Checks a list of rules as it is stored in a setting, and returns it trimmed, with "enabled" always set.
     *
     * A rule is an object with "source" and "spoken" texts, an optional boolean
     * "enabled", and optional "npc_names", "races" and "oghma_tags". A global
     * rule is stored with only source, spoken and enabled. Scope lists are
     * omitted when empty. Two rules may not share a source and the same scope.
     *
     * @return list<array{source: string, spoken: string, enabled: bool, npc_names?: list<string>, races?: list<string>, oghma_tags?: list<string>}>
     * @throws InvalidArgumentException When the list or one of its rules is not valid.
     */
    public static function normalizeRules(mixed $rules): array
    {
        if (!is_array($rules) || !array_is_list($rules)) {
            throw new InvalidArgumentException('Pronunciation rules must be a list.');
        }
        if (count($rules) > self::MAX_RULES) {
            throw new InvalidArgumentException('Pronunciation rules hold at most ' . self::MAX_RULES . ' entries.');
        }

        $normalized = [];
        $keys = [];
        foreach ($rules as $index => $rule) {
            $name = 'Pronunciation rule ' . ($index + 1);
            if (!is_array($rule) || array_is_list($rule) || array_diff(array_keys($rule), self::RULE_KEYS) !== []) {
                throw new InvalidArgumentException("{$name} must be an object with only \"source\", \"spoken\", \"enabled\", \"npc_names\", \"races\" and \"oghma_tags\".");
            }
            $enabled = array_key_exists('enabled', $rule) ? $rule['enabled'] : true;
            if (!is_bool($enabled)) {
                throw new InvalidArgumentException("{$name}: \"enabled\" must be a boolean.");
            }
            $source = self::checkedText($rule['source'] ?? null, self::MAX_SOURCE_CHARACTERS, "{$name}: \"source\"");
            $spoken = self::checkedText($rule['spoken'] ?? null, self::MAX_SPOKEN_CHARACTERS, "{$name}: \"spoken\"");
            // Invisible format characters would make a source that looks right but never matches.
            $source = (string) preg_replace('/\s+/u', ' ', $source);
            $parts = preg_match('/\p{Cf}/u', $source) === 1 ? null : self::keyParts($source);
            if ($parts === null) {
                throw new InvalidArgumentException("{$name}: \"source\" must start and end with a letter or digit, without invisible characters.");
            }
            $names = self::scopeValues($rule['npc_names'] ?? null, "{$name}: \"npc_names\"", tags: false);
            $races = self::scopeValues($rule['races'] ?? null, "{$name}: \"races\"", tags: false);
            $tags = self::scopeValues($rule['oghma_tags'] ?? null, "{$name}: \"oghma_tags\"", tags: true);
            $identity = implode("\n", $parts) . "\n" . self::scopeIdentity($names) . "\n" . self::scopeIdentity($races) . "\n" . self::scopeIdentity($tags);
            if (isset($keys[$identity])) {
                throw new InvalidArgumentException("{$name}: \"{$source}\" is already in the list for this scope.");
            }
            $keys[$identity] = true;
            $stored = ['source' => $source, 'spoken' => $spoken, 'enabled' => $enabled];
            if ($names !== []) {
                $stored['npc_names'] = $names;
            }
            if ($races !== []) {
                $stored['races'] = $races;
            }
            if ($tags !== []) {
                $stored['oghma_tags'] = $tags;
            }
            $normalized[] = $stored;
        }

        return $normalized;
    }

    /**
     * Folds a stored Oghma tag list the way a speaker's tags are compared. Over-long or blank tags are skipped.
     *
     * @return list<string>
     */
    public static function knowledgeTagsFromStored(mixed $tags): array
    {
        $values = [];
        foreach (self::tagTokens($tags) as $tag) {
            if ($tag === '' || strlen($tag) > self::MAX_TAG_BYTES) {
                continue;
            }
            $values[strtolower($tag)] = strtolower($tag);
        }

        return array_values($values);
    }

    /**
     * Returns the text with every matched word sequence replaced by its spoken text.
     *
     * An omitted scope matches only rules that name no NPC, race or tag, which
     * is how a preview and a line without a resolved speaker keep today's global
     * rules. A text that is empty, too long, or not valid UTF-8 is returned as
     * it is, and so is a text whose replacements would make it too long.
     */
    public function apply(string $text, ?PronunciationScope $scope = null): string
    {
        $active = $this->active($scope ?? PronunciationScope::none());
        if ($active['spoken'] === [] || $text === '' || strlen($text) > self::MAX_TEXT_BYTES) {
            return $text;
        }
        $parts = preg_split(self::WORD_PATTERN, $text, -1, PREG_SPLIT_DELIM_CAPTURE);
        if ($parts === false) {
            return $text;
        }

        // Words are at odd positions, each followed by the separator before the next word.
        $keys = [];
        foreach ($parts as $index => $part) {
            $keys[$index] = $index % 2 === 1 ? mb_convert_case($part, MB_CASE_FOLD_SIMPLE, 'UTF-8') : self::separatorKey($part);
        }
        $count = count($parts);
        $result = $parts[0];
        $index = 1;
        while ($index < $count) {
            // Grow the match one word at a time while it can still become a rule, and keep the longest rule.
            $key = $keys[$index];
            $matchKey = null;
            $matchEnd = $index;
            for ($end = $index; ; $end += 2) {
                if (isset($active['spoken'][$key])) {
                    $matchKey = $key;
                    $matchEnd = $end;
                }
                if ($end + 2 >= $count || !isset($active['prefixes'][$key])) {
                    break;
                }
                $key .= $keys[$end + 1] . $keys[$end + 2];
            }
            // The words of a match are skipped, so the spoken text is never matched again.
            $result .= ($matchKey === null ? $parts[$index] : $active['spoken'][$matchKey]) . $parts[$matchEnd + 1];
            $index = $matchEnd + 2;
            if (strlen($result) > self::MAX_TEXT_BYTES) {
                return $text;
            }
        }

        return $result;
    }

    /**
     * @param array{source: string, spoken: string, enabled: bool, npc_names?: list<string>, races?: list<string>, oghma_tags?: list<string>} $rule
     * @return array{key: string, parts: list<string>, spoken: string|null, priority: int, names: list<string>, races: list<string>, tags: list<string>}|null
     */
    private static function compile(array $rule, bool $builtin): ?array
    {
        $names = $rule['npc_names'] ?? [];
        $races = $rule['races'] ?? [];
        $tags = $rule['oghma_tags'] ?? [];
        // A disabled scoped rule matches nobody and suppresses nothing (donor skips disabled rows first).
        if (!$rule['enabled'] && ($names !== [] || $races !== [] || $tags !== [])) {
            return null;
        }
        $parts = self::keyParts($rule['source']);
        if ($parts === null) {
            return null;
        }
        $specificity = ($names !== [] ? 1 : 0) + ($races !== [] ? 1 : 0) + ($tags !== [] ? 1 : 0);

        return [
            'key' => implode('', $parts),
            'parts' => $parts,
            'spoken' => $rule['enabled'] ? $rule['spoken'] : null,
            'priority' => ($builtin ? 0 : self::CUSTOM_PRIORITY) + $specificity,
            'names' => $names,
            'races' => $races,
            'tags' => $tags,
        ];
    }

    /**
     * @return array{spoken: array<string, string>, prefixes: array<string, true>}
     */
    private function active(PronunciationScope $scope): array
    {
        $winners = [];
        foreach ($this->rules as $rule) {
            if (!$this->allows($rule, $scope)) {
                continue;
            }
            $current = $winners[$rule['key']] ?? null;
            // Equal priority keeps the later rule, as the donor does when the new priority is not lower.
            if ($current !== null && $current['priority'] > $rule['priority']) {
                continue;
            }
            $winners[$rule['key']] = $rule;
        }

        $spoken = [];
        $prefixes = [];
        foreach ($winners as $rule) {
            if ($rule['spoken'] === null) {
                continue;
            }
            $spoken[$rule['key']] = $rule['spoken'];
            $prefix = $rule['parts'][0];
            $count = count($rule['parts']);
            for ($index = 2; $index < $count; $index += 2) {
                $prefixes[$prefix] = true;
                $prefix .= $rule['parts'][$index - 1] . $rule['parts'][$index];
            }
        }

        return ['spoken' => $spoken, 'prefixes' => $prefixes];
    }

    /**
     * @param array{names: list<string>, races: list<string>, tags: list<string>} $rule
     */
    private function allows(array $rule, PronunciationScope $scope): bool
    {
        if ($rule['names'] !== [] && !self::valueMatches($scope->npcName, $rule['names'])) {
            return false;
        }
        if ($rule['races'] !== [] && !self::valueMatches($scope->race, $rule['races'])) {
            return false;
        }
        if ($rule['tags'] === []) {
            return true;
        }

        $knowledge = [];
        foreach ($scope->knowledgeTags as $tag) {
            if (!is_string($tag)) {
                continue;
            }
            $tag = strtolower(trim($tag));
            if ($tag !== '') {
                $knowledge[$tag] = true;
            }
        }

        if (isset($knowledge['knowall'])) {
            return true;
        }
        foreach ($rule['tags'] as $tag) {
            if (isset($knowledge[$tag])) {
                return true;
            }
        }

        return false;
    }

    /**
     * @param list<string> $allowed
     */
    private static function valueMatches(string $value, array $allowed): bool
    {
        $value = self::fold($value);
        if ($value === '') {
            return false;
        }
        foreach ($allowed as $candidate) {
            if (self::fold($candidate) === $value) {
                return true;
            }
        }

        return false;
    }

    /**
     * @return list<string>
     */
    private static function scopeValues(mixed $value, string $name, bool $tags): array
    {
        if ($value === null) {
            return [];
        }
        $limit = $tags ? self::MAX_TAG_BYTES : self::MAX_SCOPE_VALUE_BYTES;
        $tokens = [];
        if (is_string($value)) {
            if (!mb_check_encoding($value, 'UTF-8') || preg_match('/\p{Cc}/u', $value) === 1) {
                throw new InvalidArgumentException("{$name} must be text without control characters.");
            }
            $tokens = explode(',', $value);
        } elseif (is_array($value) && array_is_list($value)) {
            foreach ($value as $item) {
                if (!is_string($item) || !mb_check_encoding($item, 'UTF-8') || preg_match('/\p{Cc}/u', $item) === 1) {
                    throw new InvalidArgumentException("{$name} must be a list of text, or one comma-separated text.");
                }
                $tokens[] = $item;
            }
        } else {
            throw new InvalidArgumentException("{$name} must be a list of text, or one comma-separated text.");
        }

        $kept = [];
        foreach ($tokens as $token) {
            $token = (string) preg_replace('/^\s+|\s+$/u', '', $token);
            if ($token === '') {
                continue;
            }
            if (strlen($token) > $limit) {
                throw new InvalidArgumentException("{$name} values must be at most {$limit} bytes.");
            }
            $stored = $tags ? strtolower($token) : $token;
            $kept[self::fold($stored)] = $stored;
        }
        $kept = array_values($kept);
        if (count($kept) > self::MAX_SCOPE_VALUES) {
            throw new InvalidArgumentException("{$name} lists at most " . self::MAX_SCOPE_VALUES . ' values.');
        }
        if (strlen(implode(', ', $kept)) > self::MAX_SCOPE_JOIN_BYTES) {
            throw new InvalidArgumentException("{$name} must join to at most " . self::MAX_SCOPE_JOIN_BYTES . ' bytes.');
        }

        return $kept;
    }

    /**
     * @return list<string>
     */
    private static function tagTokens(mixed $tags): array
    {
        if ($tags === null) {
            return [];
        }
        if (is_string($tags)) {
            return mb_check_encoding($tags, 'UTF-8') ? explode(',', $tags) : [];
        }
        if (!is_array($tags) || !array_is_list($tags)) {
            return [];
        }
        $tokens = [];
        foreach ($tags as $tag) {
            if (is_string($tag) && mb_check_encoding($tag, 'UTF-8')) {
                $tokens[] = $tag;
            }
        }

        return $tokens;
    }

    /**
     * @param list<string> $values
     */
    private static function scopeIdentity(array $values): string
    {
        $folded = array_map(self::fold(...), $values);
        sort($folded);

        return implode("\n", $folded);
    }

    private static function fold(string $value): string
    {
        $value = trim($value);

        return $value === '' ? '' : mb_strtolower($value, 'UTF-8');
    }

    /**
     * Returns a rule text trimmed, after checking it is printable UTF-8 text of 1 to $maxCharacters characters.
     *
     * @throws InvalidArgumentException
     */
    private static function checkedText(mixed $value, int $maxCharacters, string $name): string
    {
        if (!is_string($value) || !mb_check_encoding($value, 'UTF-8') || preg_match('/\p{Cc}/u', $value) === 1) {
            throw new InvalidArgumentException("{$name} must be text without control characters.");
        }
        $value = (string) preg_replace('/^\s+|\s+$/u', '', $value);
        if ($value === '' || mb_strlen($value, 'UTF-8') > $maxCharacters) {
            throw new InvalidArgumentException("{$name} must hold 1 to {$maxCharacters} characters.");
        }

        return $value;
    }

    /**
     * Returns a source's words, case-folded, and the separators between them, normalized; null when it does not start and end with a word.
     *
     * Words are at even positions; joined, the parts are the key the source is matched by.
     *
     * @return list<string>|null
     */
    private static function keyParts(string $source): ?array
    {
        $parts = preg_split(self::WORD_PATTERN, $source, -1, PREG_SPLIT_DELIM_CAPTURE);
        if ($parts === false || count($parts) < 3 || $parts[0] !== '' || end($parts) !== '') {
            return null;
        }
        $parts = array_slice($parts, 1, -1);
        foreach ($parts as $index => $part) {
            $parts[$index] = $index % 2 === 0 ? mb_convert_case($part, MB_CASE_FOLD_SIMPLE, 'UTF-8') : self::separatorKey($part);
        }

        return $parts;
    }

    /**
     * Returns a separator as it is compared: typographic apostrophes as plain ones and any run of spaces as one space.
     */
    private static function separatorKey(string $separator): string
    {
        if ($separator === '') {
            return '';
        }

        return (string) preg_replace('/\s+/u', ' ', str_replace("\u{2019}", "'", $separator));
    }
}
