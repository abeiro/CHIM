<?php

/** Validates the versioned full-output receipt (audio or subtitle) before checking the existing delivery record. */
declare(strict_types=1);

namespace Chim\Workers\Relationships;

final readonly class RelationshipOutputReceipt
{
    private const UUID = '/\A[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\z/';

    /** The line's audio played to the end. */
    public const AUDIO = 'audio_completed';

    /** The line had no audio, or its audio failed, and its whole subtitle was shown. */
    public const SUBTITLE = 'subtitle_completed';

    /** Only a complete relationship output envelope can create a receipt. */
    private function __construct(
        public string $playthroughId,
        public string $sessionId,
        public string $requestId,
        public ?string $chainId,
        public int $messageId,
        public string $grant,
        public string $outcome
    ) {
    }

    /** Returns no proof for ordinary played receipts, interrupted output or unrelated presentation. */
    public static function fromSpoken(array $body): ?self
    {
        $proof = $body['relationship_output'] ?? null;
        if (($body['type'] ?? null) !== 'dialogue.spoken' || ($body['status'] ?? null) !== 'spoken'
            || array_key_exists('player_presentation', $body)
            || !is_array($proof) || count($proof) !== 3
            || ($proof['version'] ?? null) !== 1 || !in_array($proof['outcome'] ?? null, [self::AUDIO, self::SUBTITLE], true)
            || !is_int($body['message_id'] ?? null) || $body['message_id'] < 1
            || !self::isUuid($body['playthrough_id'] ?? null) || !self::isUuid($body['session_id'] ?? null)
            || !self::isUuid($proof['grant'] ?? null)
            || !self::isOriginId($body['request_id'] ?? null)
            || (isset($body['chain_id']) && !self::isOriginId($body['chain_id']))
        ) {
            return null;
        }

        return new self(
            $body['playthrough_id'],
            $body['session_id'],
            $body['request_id'],
            $body['chain_id'] ?? null,
            $body['message_id'],
            $proof['grant'],
            $proof['outcome']
        );
    }

    /** Requires the exact delivered message origin and currently qualified grant. */
    public function matchesDelivery(
        string $playthroughId,
        string $sessionId,
        string $requestId,
        ?string $chainId,
        int $messageId,
        string $currentGrant
    ): bool {
        return $this->playthroughId === $playthroughId && $this->sessionId === $sessionId
            && $this->requestId === $requestId && $this->chainId === $chainId
            && $this->messageId === $messageId && $this->grant === $currentGrant;
    }

    /** UUIDs must match the native wire form exactly. */
    private static function isUuid(mixed $value): bool
    {
        return is_string($value) && preg_match(self::UUID, $value) === 1;
    }

    /** Request and chain IDs use the existing bounded dialogue identifier form. */
    private static function isOriginId(mixed $value): bool
    {
        return is_string($value) && $value !== '' && strlen($value) <= 128 && trim($value) === $value;
    }
}
