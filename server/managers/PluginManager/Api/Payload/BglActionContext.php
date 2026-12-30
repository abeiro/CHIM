<?php

/**
 * One moment of a Background Life NPC's life at which plugins may offer actions (bgl.actions.offer) and at which
 * one of them was chosen (bgl.action.chosen).
 *
 * occasion says which moment. Today it is only "after_talk": the NPC (characterId, name) just talked with someone
 * (partnerName; partnerCharacterId when CHIM knows that person) while away from the player, and lines and summary
 * are that talk. place, locationId and interior are where the NPC is, as its newest position has it; null when
 * unknown.
 *
 * toward and from are the CHIM relationship (SentimentManager) of the NPC toward the partner and of the partner
 * toward the NPC, faded to this moment, or null when the pair has none or the partner is unknown:
 * kinship (parent, child, sibling, spouse, relative, family or null), labels (the label types, such as "Lover",
 * "Bedmate" or "Close Ally"), feelings (the 17 feelings, 0 to 100, by name) and learned (false for a bio seed only).
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Payload;

final class BglActionContext
{
    public const AFTER_TALK = 'after_talk';

    /**
     * @param list<array{speaker: string, text: string}> $lines
     * @param array{kinship: ?string, labels: list<string>, feelings: array<string, int>, learned: bool}|null $toward
     * @param array{kinship: ?string, labels: list<string>, feelings: array<string, int>, learned: bool}|null $from
     */
    public function __construct(
        public readonly string $occasion,
        public readonly string $playthroughId,
        public readonly int $gamets,
        public readonly int $gametm,
        public readonly int $characterId,
        public readonly string $name,
        public readonly ?int $partnerCharacterId,
        public readonly string $partnerName,
        public readonly ?int $locationId,
        public readonly ?string $place,
        public readonly ?bool $interior,
        public readonly array $lines,
        public readonly string $summary,
        public readonly ?array $toward,
        public readonly ?array $from,
    ) {
    }

    /**
     * Tells whether the relationship, in either direction, has one of these label types (case ignored).
     *
     * @param list<string> $labels
     */
    public function hasLabel(array $labels): bool
    {
        $wanted = array_map('mb_strtolower', $labels);
        foreach ([$this->toward, $this->from] as $side) {
            foreach ($side['labels'] ?? [] as $label) {
                if (in_array(mb_strtolower($label), $wanted, true)) {
                    return true;
                }
            }
        }

        return false;
    }

    /**
     * The kinship the pair knows, from the NPC's side, else the partner's; null when none.
     */
    public function kinship(): ?string
    {
        return $this->toward['kinship'] ?? $this->from['kinship'] ?? null;
    }
}
