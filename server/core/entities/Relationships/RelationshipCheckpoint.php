<?php

/** Holds the validated version-one payload for a relationship checkpoint. */
declare(strict_types=1);

namespace Chevo\Core\Entities\Relationships;

use InvalidArgumentException;
use stdClass;

final readonly class RelationshipCheckpoint
{
    public const MAX_PAIRS = 128;

    /** Keeps a bounded map of outgoing pair state and the issuing session's closed-through sequence. */
    public function __construct(public array $pairs, public int $closedThrough)
    {
        if (count($pairs) > self::MAX_PAIRS || $closedThrough < 0) {
            throw new InvalidArgumentException('Invalid relationship checkpoint size or sequence.');
        }
        foreach ($pairs as $key => $state) {
            if (!is_string($key) || !$state instanceof RelationshipState
                || preg_match('/\A([1-9][0-9]*):(player|npc):([1-9][0-9]*)?\z/', $key, $parts) !== 1
                || (new RelationshipPair((int) $parts[1], $parts[2], isset($parts[3]) ? (int) $parts[3] : null))->key() !== $key
            ) {
                throw new InvalidArgumentException('Invalid relationship checkpoint pair.');
            }
        }
    }

    /** Serializes only gameplay state and compact sequence metadata. */
    public function payload(): array
    {
        $pairs = [];
        foreach ($this->pairs as $key => $state) {
            $pairs[$key] = [
                'affinityDelta' => $state->affinityDelta,
                'typeOverride' => $state->typeOverride,
                'affinityBaselineRevision' => $state->affinityBaselineRevision,
                'typeBaselineRevision' => $state->typeBaselineRevision,
            ];
        }

        return ['pairs' => (object) $pairs, 'closedThrough' => $this->closedThrough];
    }

    /** Refuses an invalid stored payload in full rather than restoring a partial checkpoint. */
    public static function fromPayload(stdClass $payload): self
    {
        if (count(get_object_vars($payload)) !== 2 || !(($payload->pairs ?? null) instanceof stdClass)
            || !is_int($payload->closedThrough ?? null)
        ) {
            throw new InvalidArgumentException('Invalid relationship checkpoint payload.');
        }
        $pairs = [];
        foreach (get_object_vars($payload->pairs) as $key => $data) {
            if (!$data instanceof stdClass || count(get_object_vars($data)) !== 4
                || !is_int($data->affinityDelta ?? null)
                || !property_exists($data, 'typeOverride') || ($data->typeOverride !== null && !is_string($data->typeOverride))
                || !is_int($data->affinityBaselineRevision ?? null) || !is_int($data->typeBaselineRevision ?? null)
            ) {
                throw new InvalidArgumentException('Invalid relationship checkpoint pair state.');
            }
            $pairs[$key] = new RelationshipState(
                $data->affinityDelta,
                $data->typeOverride,
                $data->affinityBaselineRevision,
                $data->typeBaselineRevision
            );
        }

        return new self($pairs, $payload->closedThrough);
    }
}
