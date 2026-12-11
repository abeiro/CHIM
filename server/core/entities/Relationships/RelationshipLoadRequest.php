<?php

/** Reads an optional relationship checkpoint without changing legacy save validation. */
declare(strict_types=1);

namespace Chevo\Core\Entities\Relationships;

final readonly class RelationshipLoadRequest
{
    /**
     * Only the wire decoder constructs load requests.
     *
     * $retention is true only when the native client sent relationship_retention=true beside the checkpoint.
     */
    private function __construct(public string $state, public ?string $token = null, public bool $retention = false)
    {
    }

    /**
     * Invalid plugin data falls back to authored state while the NPC load still proceeds.
     *
     * The top-level relationship_retention marker is read separately: a client that sends none is unchanged,
     * true means it can apply a retained checkpoint, and any other sent value makes the request invalid.
     */
    public static function decode(mixed $value, bool $retentionSent = false, mixed $retention = null): self
    {
        if ($retentionSent && $retention !== true) {
            return new self('invalid');
        }
        if (is_array($value) && ($value['version'] ?? null) === 1) {
            if (($value['state'] ?? null) === 'missing' && count($value) === 2) {
                return new self('missing', null, $retentionSent);
            }
            if (($value['state'] ?? null) === 'present' && count($value) === 3 && self::isUuid($value['token'] ?? null)) {
                return new self('present', $value['token'], $retentionSent);
            }
        }

        return new self('invalid');
    }

    /** Recognizes exactly the lowercase UUID format used by the native checkpoint protocol. */
    public static function isUuid(mixed $value): bool
    {
        return is_string($value) && preg_match('/\A[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\z/', $value) === 1;
    }
}
