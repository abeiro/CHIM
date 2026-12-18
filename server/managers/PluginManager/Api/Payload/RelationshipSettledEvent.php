<?php

/**
 * Sent with relationship.settled (deferred): the game applied a learned change to how an NPC sees someone.
 *
 * A change is first offered to the game and only counts once the game applies it after a fully spoken reply, so
 * this fires then, once per changed pair. It covers changes from dialogue evaluation (source
 * "dialogue_evaluation") and from plugins (source "plugin"). checkpointToken and parentToken name the save's
 * relationship checkpoint that now holds the change and the one before it, so a plugin can tell the branches of
 * a reloaded save apart.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Payload;

use Chim\Managers\PluginManager\Api\DeferredEvent;
use InvalidArgumentException;

final class RelationshipSettledEvent implements DeferredEvent
{
    /**
     * @param int $sourceCharacterId The NPC whose view changed.
     * @param string $targetKind "player" or "npc".
     * @param int|null $targetCharacterId The NPC seen, for target kind "npc".
     * @param array{affinity: int, type: string} $before
     * @param array{affinity: int, type: string} $after
     */
    public function __construct(
        public readonly string $playthroughId,
        public readonly string $checkpointToken,
        public readonly ?string $parentToken,
        public readonly int $sourceCharacterId,
        public readonly string $targetKind,
        public readonly ?int $targetCharacterId,
        public readonly string $source,
        public readonly array $before,
        public readonly array $after,
    ) {
    }

    /**
     * Returns the payload as plain values.
     *
     * @return array<string, mixed>
     */
    public function toArray(): array
    {
        return [
            'playthrough_id' => $this->playthroughId,
            'checkpoint_token' => $this->checkpointToken,
            'parent_token' => $this->parentToken,
            'source_character_id' => $this->sourceCharacterId,
            'target_kind' => $this->targetKind,
            'target_character_id' => $this->targetCharacterId,
            'source' => $this->source,
            'before' => $this->before,
            'after' => $this->after,
        ];
    }

    /**
     * Rebuilds the payload from toArray().
     *
     * @param array<string, mixed> $data
     * @throws InvalidArgumentException When a field is missing or of the wrong type.
     */
    public static function fromArray(array $data): static
    {
        $state = static function (string $field) use ($data): array {
            $value = DeferredData::array($data, $field);

            return ['affinity' => DeferredData::int($value, 'affinity'), 'type' => DeferredData::string($value, 'type')];
        };

        return new static(
            DeferredData::string($data, 'playthrough_id'),
            DeferredData::string($data, 'checkpoint_token'),
            DeferredData::nullableString($data, 'parent_token'),
            DeferredData::int($data, 'source_character_id'),
            DeferredData::string($data, 'target_kind'),
            DeferredData::nullableInt($data, 'target_character_id'),
            DeferredData::string($data, 'source'),
            $state('before'),
            $state('after'),
        );
    }
}
