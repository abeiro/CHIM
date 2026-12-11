<?php

/** Reads server-authored relationship provenance frozen into a published NPC message. */
declare(strict_types=1);

namespace Chevo\Workers\Relationships;

use Chevo\Core\Entities\Relationships\RelationshipLoadRequest;
use Chevo\Core\Entities\Relationships\RelationshipPair;
use InvalidArgumentException;

final readonly class RelationshipPublishedOrigin
{
    /** Only the exact published witness may create this origin. */
    private function __construct(
        public string $exchange,
        public RelationshipPair $pair,
        public array $messages,
        public string $speakerSide,
        public ?int $inputEvent,
        public ?string $inputHash
    ) {
    }

    /** Refuses incomplete, ambiguous and unbounded provenance. */
    public static function read(mixed $value, int $message): ?self
    {
        if (!is_array($value) || ($value['version'] ?? null) !== 1 || !RelationshipLoadRequest::isUuid($value['exchange_id'] ?? null)
            || !is_int($value['source_character_id'] ?? null) || !is_string($value['target_kind'] ?? null)
            || (isset($value['target_character_id']) && !is_int($value['target_character_id']))
            || !in_array($value['speaker_side'] ?? null, ['source', 'target'], true)
            || !is_array($value['message_ids'] ?? null) || !array_is_list($value['message_ids'])
            || count($value['message_ids']) > 8 || !in_array($message, $value['message_ids'], true)
        ) {
            return null;
        }
        $messages = [];
        foreach ($value['message_ids'] as $id) {
            if (!is_int($id) || $id < 1 || isset($messages[$id])) {
                return null;
            }
            $messages[$id] = true;
        }
        try {
            $pair = new RelationshipPair($value['source_character_id'], $value['target_kind'], $value['target_character_id'] ?? null);
        } catch (InvalidArgumentException) {
            return null;
        }
        $input = $value['input_event_id'] ?? null;
        $hash = $value['input_text_sha256'] ?? null;
        if ($pair->targetKind === 'player') {
            if ($value['speaker_side'] !== 'source' || !is_int($input) || $input < 1
                || !is_string($hash) || preg_match('/\A[0-9a-f]{64}\z/', $hash) !== 1
            ) {
                return null;
            }
        } elseif ($input !== null || $hash !== null) {
            return null;
        }

        return new self($value['exchange_id'], $pair, $value['message_ids'], $value['speaker_side'], $input, $hash);
    }

    /** The identical exchange witness expected on every segment. Contains no raw dialogue. */
    public function exchangeWitness(): array
    {
        return [
            'version' => 1,
            'source_character_id' => $this->pair->source,
            'target_kind' => $this->pair->targetKind,
            'target_character_id' => $this->pair->targetId,
            'message_ids' => $this->messages,
            'input_event_id' => $this->inputEvent,
            'input_text_sha256' => $this->inputHash,
        ];
    }
}
