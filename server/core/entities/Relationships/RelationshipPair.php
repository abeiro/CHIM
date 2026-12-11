<?php

/** Identifies one directed relationship within a playthrough. */
declare(strict_types=1);

namespace Chevo\Core\Entities\Relationships;

use InvalidArgumentException;

final readonly class RelationshipPair
{
    /** A player target is scoped by the checkpoint's playthrough and has no NPC ID. */
    public function __construct(
        public int $source,
        public string $targetKind,
        public ?int $targetId
    ) {
        if ($source < 1
            || ($targetKind === 'player' && $targetId !== null)
            || ($targetKind === 'npc' && ($targetId === null || $targetId < 1 || $targetId === $source))
            || !in_array($targetKind, ['player', 'npc'], true)
        ) {
            throw new InvalidArgumentException('Invalid directed relationship pair.');
        }
    }

    /** Keeps the two target kinds disjoint in a playthrough's checkpoint. */
    public function key(): string
    {
        return $this->source . ':' . $this->targetKind . ':' . ($this->targetId ?? '');
    }
}
