<?php

/**
 * Sent with npc.plan.finished (deferred, API 2.1): an NPC plan ended.
 *
 * status is completed, failed, cancelled or rewound (a load from before the plan was made). reason is the short
 * code the plan stopped with, such as "replaced", "cancelled" or "timeout", when there is one. origin is who made
 * the plan, for example the assistant.
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Payload;

use Chim\Managers\PluginManager\Api\DeferredEvent;
use InvalidArgumentException;

final class NpcPlanFinishedEvent implements DeferredEvent
{
    public function __construct(
        public readonly string $playthroughId,
        public readonly string $planId,
        public readonly int $characterId,
        public readonly string $status,
        public readonly ?string $reason,
        public readonly string $origin,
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
            'plan_id' => $this->planId,
            'character_id' => $this->characterId,
            'status' => $this->status,
            'reason' => $this->reason,
            'origin' => $this->origin,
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
        return new static(
            DeferredData::string($data, 'playthrough_id'),
            DeferredData::string($data, 'plan_id'),
            DeferredData::int($data, 'character_id'),
            DeferredData::string($data, 'status'),
            DeferredData::nullableString($data, 'reason'),
            DeferredData::string($data, 'origin'),
        );
    }
}
