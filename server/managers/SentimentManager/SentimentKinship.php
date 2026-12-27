<?php

/**
 * Kinship between two NPCs and what it changes in their sentiments.
 *
 * A pair's kinship is what the target is to the source: parent, child, sibling, spouse, relative (SentimentQuestions
 * ::KINSHIP), or 'family' when they are family but the tie is not known. It comes from the pair's own state (own()):
 * a Familial record with its kinship (learned from the kinship question), else the bio seed's relation, else the text of
 * a Familial record, else 'family' for a Familial record that names no tie. A pair whose own state knows nothing takes
 * the other direction's kinship, inverted (inverse()), when it is read or evaluated; nothing is written into the other
 * pair's state.
 *
 * A blood or family tie (parent, child, sibling, relative) blocks romance: Desire is 0, when a feeling is applied and
 * when it is read, and the romantic and sexual labels are left out. Love stays, as family love. A spouse, and a
 * 'family' tie of unknown kind, block nothing. Requests toward the player never carry a kinship.
 */
declare(strict_types=1);

namespace Chim\Managers\SentimentManager;

final class SentimentKinship
{
    public const FAMILY = 'family';
    // Ties that block romance: Desire 0 and no ROMANTIC_LABELS.
    public const BLOCKING = ['parent', 'child', 'sibling', 'relative'];
    public const ROMANTIC_LABELS = ['Lover', 'Crush', 'Romantic Attachment', 'Secret Admirer', 'Bedmate', 'Shared Intimacy', 'Ex-Lover'];

    // The Familial label of a tie, read from the NPC that feels it: Adrianne's tie to her father (kinship parent) is
    // "Child Of" him. The kinship field keeps its meaning (what the target is to the NPC).
    public const LABELS = ['parent' => 'Child Of', 'child' => 'Parent Of', 'sibling' => 'Sibling Of', 'spouse' => 'Spouse Of', 'relative' => 'Relative Of'];

    // Words of a relation or a Familial text, per tie. Order matters: in-law before sibling and parent.
    private const WORDS = [
        'relative' => '/\b(cousins?|aunts?|uncles?|nieces?|nephews?|grand(father|mother|parents?|son|daughter|child(ren)?|ma|pa)|\w+-in-law)\b/u',
        'spouse' => '/\b(husband|wife|spouse|consort)\b/u',
        'parent' => '/\b(father|mother|dad|mum|mom|step-?father|step-?mother|parents?)\b/u',
        'child' => '/\b(sons?|daughters?|step-?sons?|step-?daughters?)\b/u',
        'sibling' => '/\b(brothers?|sisters?|siblings?|twins?|half-(brother|sister))\b/u',
    ];
    // Figurative kinship: a relation or text with these words names no tie.
    private const FIGURATIVE = '/\b((shield|sworn|blood|battle|war)[- ]?(brother|sister)s?|in arms|in faith|priest(ess)?|guild|companions?|order)\b/u';

    /**
     * The kinship the pair's own state knows, or null.
     *
     * @param array<string, mixed>|null $state
     */
    public static function own(?array $state): ?string
    {
        if ($state === null) {
            return null;
        }
        $familial = null;
        foreach ($state['evidence'] ?? [] as $record) {
            if (is_array($record) && ($record['type'] ?? null) === 'Familial') {
                if (isset(SentimentQuestions::KINSHIP[$record['kinship'] ?? ''])) {
                    return $record['kinship'];
                }
                $familial ??= $record;
            }
        }
        $seed = is_array($state['seed'] ?? null) ? $state['seed'] : (is_array($state['origin']['seed'] ?? null) ? $state['origin']['seed'] : null);
        $relation = is_string($seed['relation'] ?? null) ? self::fromText($seed['relation'], true) : null;
        if ($relation !== null) {
            return $relation;
        }
        if ($familial === null) {
            return null;
        }

        return self::fromText((string) ($familial['evidence'] ?? ''), false) ?? self::FAMILY;
    }

    /**
     * The kinship of a pair: its own, else the other direction's inverted.
     *
     * @param array<string, mixed>|null $state
     * @param array<string, mixed>|null $inverseState The other direction's state.
     */
    public static function ofPair(?array $state, ?array $inverseState): ?string
    {
        return self::own($state) ?? self::inverse(self::own($inverseState));
    }

    /**
     * The same tie seen from the other NPC: a parent's child is its child's parent.
     */
    public static function inverse(?string $kinship): ?string
    {
        return match ($kinship) {
            'parent' => 'child',
            'child' => 'parent',
            default => $kinship,
        };
    }

    public static function blocks(?string $kinship): bool
    {
        return in_array($kinship, self::BLOCKING, true);
    }

    /**
     * Reads a tie from a text. A relation ("sister", "father") is the target's role to the source, so it gives the
     * direction; a Familial record's text does not, so a parent or child there is a relative. Figurative kinship, no
     * tie, or ties of two kinds give null.
     */
    public static function fromText(string $text, bool $directional): ?string
    {
        $text = mb_strtolower($text);
        if (preg_match(self::FIGURATIVE, $text) === 1) {
            return null;
        }
        $found = [];
        foreach (self::WORDS as $kinship => $pattern) {
            if (preg_match($pattern, $text) === 1) {
                $found[] = !$directional && in_array($kinship, ['parent', 'child'], true) ? 'relative' : $kinship;
                // An in-law is only that, not also the sibling or parent its word contains.
                if ($kinship === 'relative' && str_contains($text, '-in-law')) {
                    break;
                }
            }
        }
        $found = array_values(array_unique($found));

        return count($found) === 1 ? $found[0] : null;
    }

    /**
     * A vector with what a tie blocks: Desire 0.
     *
     * @param array<string, int> $vector
     * @return array<string, int>
     */
    public static function vector(array $vector, ?string $kinship): array
    {
        if (self::blocks($kinship) && isset($vector['Desire'])) {
            $vector['Desire'] = 0;
        }

        return $vector;
    }

    /**
     * Labels with what a tie changes: no romantic or sexual label for a blocking tie, and a Familial label named by the
     * tie ("Sibling"), added when the pair's own evidence has none (a tie known only from the other direction).
     *
     * @param list<array<string, mixed>> $labels
     * @return list<array<string, mixed>>
     */
    public static function labels(array $labels, ?string $kinship): array
    {
        if ($kinship === null) {
            return $labels;
        }
        if (self::blocks($kinship)) {
            $labels = array_values(array_filter($labels, static fn (array $label): bool => !in_array($label['type'] ?? null, self::ROMANTIC_LABELS, true)));
        }
        $name = self::LABELS[$kinship] ?? null;
        foreach ($labels as $index => $label) {
            if (($label['type'] ?? null) === 'Familial') {
                if ($name !== null) {
                    $labels[$index]['descriptor'] = $name;
                    $labels[$index]['displayName'] = $name;
                }

                return $labels;
            }
        }
        $labels[] = ['type' => 'Familial', 'category' => 'Relationship', 'source' => 'Context', 'strength' => null,
            'descriptor' => $name, 'displayName' => $name ?? 'Familial'];

        return $labels;
    }

    /**
     * The known_relationship line of an NPC -> NPC request.
     */
    public static function context(string $speaker, string $listener, string $kinship): string
    {
        if ($kinship === self::FAMILY) {
            return sprintf('%s and %s are family (established earlier; the exact tie is not stated).', $speaker, $listener);
        }
        $line = sprintf('%s is %s\'s %s (established earlier).', $listener, $speaker, $kinship === 'relative' ? 'relative' : $kinship);

        return self::blocks($kinship)
            ? $line . ' Their warmth is family love: never read it as romantic or sexual desire.'
            : $line;
    }
}
