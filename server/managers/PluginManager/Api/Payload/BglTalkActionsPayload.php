<?php

/**
 * Filtered by bgl.talk.actions: two NPCs are about to have a Background Life conversation, and a plugin may offer
 * them actions the talk can lead to.
 *
 * Background Life writes the conversation with one model call. Every action a plugin offers with offer() is listed
 * in that call's prompt with its description, and the model may name one in its answer when the two clearly agreed
 * to it. The plugin that offered it then hears bgl.talk.action (BglTalkActionPayload) and says what happened.
 * Offering costs no extra model call, and an offer the model does not take is forgotten.
 *
 * $first is the roster NPC, the one whose run it is, and $second is its partner. characterId is null for someone
 * CHIM does not know. $relations lists what core knows of how each feels about the other, for the pair in both
 * directions: the relation text of the NPC's biography seed, the labels of its newest sentiment row, such as
 * Lover or Romantic Attachment, and kinship (parent, child, sibling, spouse, relative, family or null) when CHIM
 * knows it from play. $interior says whether the roster NPC is in an interior cell, null when unknown. It is empty when neither is a known NPC, or nothing is stored.
 *
 * The filter runs in the Background Life worker, nobody waits on it, but keep it quick. At most MAX_OFFERS actions
 * per plugin.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Payload;

use Chim\Managers\PluginManager\Api\TurnKind;
use InvalidArgumentException;

final class BglTalkActionsPayload
{
    public const MAX_OFFERS = 3;
    public const MAX_DESCRIPTION = 300;
    public const NAME_PATTERN = '/\A[a-z][a-z0-9_]{0,31}\z/';

    /**
     * @param array{characterId: int|null, name: string} $first The roster NPC.
     * @param array{characterId: int|null, name: string} $second Its partner.
     * @param string|null $place The name of where they are, or null.
     * @param list<array{from: string, to: string, relation: string|null, labels: list<string>, kinship: string|null}> $relations
     * @param bool|null $interior Whether the roster NPC is in an interior cell; null when unknown.
     * @param list<array{name: string, description: string}> $offered What plugins offered so far.
     */
    public function __construct(
        public readonly string $playthroughId,
        public readonly int $gamets,
        public readonly array $first,
        public readonly array $second,
        public readonly ?string $place = null,
        public readonly ?int $locationId = null,
        public readonly array $relations = [],
        public readonly array $offered = [],
        public readonly ?bool $interior = null,
    ) {
    }

    /**
     * The turn kind of the conversation, so the filter runs as a background turn.
     */
    public function turnKind(): string
    {
        return TurnKind::BGL_CONVERSATION;
    }

    /**
     * Returns a copy that also offers an action. $name is lowercase snake_case of at most 32 characters and is the
     * word the model answers with; $description (1 to 300 characters) says what it is and when to choose it.
     *
     * @throws InvalidArgumentException When the name or description is out of range, the name is already offered, or there are too many offers.
     */
    public function offer(string $name, string $description): self
    {
        $description = trim((string) preg_replace('/\s+/u', ' ', $description));
        if (preg_match(self::NAME_PATTERN, $name) !== 1) {
            throw new InvalidArgumentException('An action name is lowercase snake_case of at most 32 characters, such as "make_love".');
        }
        if ($description === '' || !mb_check_encoding($description, 'UTF-8') || mb_strlen($description) > self::MAX_DESCRIPTION) {
            throw new InvalidArgumentException('The description is 1 to ' . self::MAX_DESCRIPTION . ' characters of valid UTF-8.');
        }
        if (in_array($name, array_column($this->offered, 'name'), true)) {
            throw new InvalidArgumentException("'{$name}' is already offered.");
        }
        if (count($this->offered) >= self::MAX_OFFERS) {
            throw new InvalidArgumentException('A plugin may offer at most ' . self::MAX_OFFERS . ' actions.');
        }

        return new self($this->playthroughId, $this->gamets, $this->first, $this->second, $this->place, $this->locationId,
            $this->relations, [...$this->offered, ['name' => $name, 'description' => $description]], $this->interior);
    }
}
