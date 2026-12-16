<?php

/** Admits exact first-settled delivery proof from existing queued and context rows. */
declare(strict_types=1);

namespace Chim\Workers\Relationships;

use Chim\Core\Entities\Relationships\RelationshipPair;
use Chim\Core\Entities\System\ContextEvent;
use Chim\Core\Entities\System\QueuedMessage;
use Chim\Core\Entities\System\RelationshipSession;
use Chim\Managers\MessageHandler\Message\MessageStatus;

final class RelationshipReceiptAdmission
{
    /**
     * Called inside the existing serialized dialogue transaction after legacy settlement.
     * Returns an acknowledgement only once every exact segment is proven.
     */
    public static function record(array $body, ?QueuedMessage $message, array $settlement): ?array
    {
        $receipt = RelationshipOutputReceipt::fromSpoken($body);
        $payload = $message?->getPayload();
        $eventId = $settlement['event_id'] ?? null;
        if ($receipt === null || $message === null || $message->getStatus() !== MessageStatus::Delivered
            || !is_array($payload) || ($payload['type'] ?? null) !== 'dialogue.result'
            || ($payload['result']['kind'] ?? null) !== 'npc_reply'
            || ($receipt->outcome === RelationshipOutputReceipt::AUDIO && !is_array($payload['result']['audio'] ?? null))
            || !is_int($eventId) || $eventId < 1 || ($settlement['dialogue_status'] ?? null) !== 'spoken'
        ) {
            return null;
        }
        $origin = RelationshipPublishedOrigin::read($payload['relationship_origin'] ?? null, $receipt->messageId);
        $grant = $payload['relationship_origin']['grant'] ?? null;
        $session = $payload['session_id'] ?? null;
        $playthrough = $payload['relationship_origin']['playthrough_id'] ?? null;
        $chain = $payload['chain_id'] ?? null;
        $request = $payload['origin_request_id'] ?? null;
        if ($origin === null || !is_string($grant) || !is_string($session) || !is_string($playthrough)
            || ($chain !== null && !is_string($chain)) || $message->getId() === null
            || !is_string($request)
            || !$receipt->matchesDelivery($playthrough, $session, $request, $chain, $message->getId(), $grant)
            || !RelationshipSession::matches($playthrough, $session, $grant)
        ) {
            return null;
        }

        $event = ContextEvent::find($eventId);
        $text = $payload['result']['speech']['text'] ?? null;
        if (!self::isPlayed($event, $receipt->playthroughId, $receipt->messageId)
            || $event->getRequestId() !== $receipt->requestId || $event->getChainId() !== $receipt->chainId
            || !is_string($text) || $text === '' || ($event->getPayload()['text'] ?? null) !== $text
            || !self::hasDirectParties($event, $origin->pair, $origin->speakerSide)
            || self::originalInput($receipt->playthroughId, $receipt->requestId, $receipt->chainId, $origin) === false
        ) {
            return null;
        }

        $witness = $origin->exchangeWitness() + ['request_id' => $request, 'chain_id' => $chain];
        if (isset($payload['relationship_origin']['stream_final'])) {
            $witness['stream_final'] = $payload['relationship_origin']['stream_final'];
        }
        $proofs = RelationshipSession::recordProof(
            $playthrough, $origin->pair, $grant, $origin->exchange, $receipt->messageId, $eventId, $origin->speakerSide,
            hash('sha256', $text), $witness, ($settlement['applied'] ?? null) === true
        );

        $complete = self::completeWitness($proofs);
        if ($complete === null) {
            return null;
        }
        $matched = [];
        $hasTarget = $origin->inputEvent !== null;
        foreach ($proofs as $proof) {
            $id = (int) $proof['message_id'];
            if (!in_array($id, $complete['message_ids'], true)) {
                return null;
            }
            $row = ContextEvent::find((int) $proof['event_id']);
            $rowText = $row?->getPayload()['text'] ?? null;
            if (!self::isPlayed($row, $playthrough, $id) || !is_string($rowText)
                || hash('sha256', $rowText) !== $proof['text_sha256']
                || !self::hasDirectParties($row, $origin->pair, $proof['speaker_side'])
            ) {
                return null;
            }
            $matched[$id] = true;
            $hasTarget = $hasTarget || $proof['speaker_side'] === 'target';
        }

        return $hasTarget && count($matched) === count($complete['message_ids'])
            ? ['version' => 1, 'evidence_id' => $origin->exchange]
            : null;
    }

    /**
     * Proofs are read in queue order regardless of playback report order. A batch repeats the full list.
     * A stream must grow by exactly one ID per line and end with a seal. Every other field must match.
     */
    private static function completeWitness(array $proofs): ?array {
        if ($proofs === [] || count($proofs) > 8) {
            return null;
        }
        $ids = array_map('intval', array_column($proofs, 'message_id'));
        $witness = null;
        foreach ($proofs as $index => $proof) {
            $metadata = json_decode($proof['origin'], true);
            if (!is_array($metadata)) {
                return null;
            }
            if (array_key_exists('stream_final', $metadata)) {
                if ($metadata['stream_final'] !== ($index === count($ids) - 1)
                    || ($metadata['message_ids'] ?? null) !== array_slice($ids, 0, $index + 1)) {
                    return null;
                }
                $metadata['message_ids'] = $ids;
                $metadata['stream_final'] = true;
            }
            if (($metadata['message_ids'] ?? null) !== $ids || ($witness !== null && $witness !== $metadata)) {
                return null;
            }
            $witness = $metadata;
        }

        return $witness;
    }

    /** Reconstructs one exact acknowledged exchange from surviving hashed context. */
    public static function capture(string $playthrough, string $exchange, array $proofs): ?array
    {
        $metadata = self::completeWitness($proofs);
        if ($metadata === null
            || !is_int($metadata['affinity_baseline_revision'] ?? null) || $metadata['affinity_baseline_revision'] < 0
            || !is_int($metadata['type_baseline_revision'] ?? null) || $metadata['type_baseline_revision'] < 0
        ) {
            return null;
        }
        $lines = [];
        $pair = null;
        $original = null;
        $targetSpoke = false;
        foreach ($proofs as $proof) {
            $message = (int) $proof['message_id'];
            $side = $proof['speaker_side'];
            $origin = RelationshipPublishedOrigin::read(
                $metadata + ['exchange_id' => $exchange, 'speaker_side' => $side],
                $message
            );
            $event = ContextEvent::find((int) $proof['event_id']);
            $text = $event?->getPayload()['text'] ?? null;
            if ($origin === null || !self::isPlayed($event, $playthrough, $message)
                || $event->getRequestId() !== ($metadata['request_id'] ?? null) || $event->getChainId() !== ($metadata['chain_id'] ?? null)
                || !is_string($text) || $text === '' || strlen($text) > 768 || hash('sha256', $text) !== $proof['text_sha256']
                || !self::hasDirectParties($event, $origin->pair, $side)
            ) {
                return null;
            }
            $input = self::originalInput($playthrough, $event->getRequestId(), $event->getChainId(), $origin);
            if ($input === false || (is_string($input) && strlen($input) > 768)) {
                return null;
            }
            $original = $input;
            $pair = $origin->pair;
            $lines[$message] = ['speaker' => $side, 'text' => $text];
            $targetSpoke = $targetSpoke || $side === 'target' || $input !== null;
        }
        if (!$targetSpoke || count($lines) !== count($metadata['message_ids'])
            || count($lines) + (int) ($original !== null) > 8
        ) {
            return null;
        }
        $ordered = $original === null ? [] : [['speaker' => 'target', 'text' => $original]];
        foreach ($metadata['message_ids'] as $id) {
            if (!isset($lines[$id])) {
                return null;
            }
            $ordered[] = $lines[$id];
        }

        return [
            'pair' => $pair, 'lines' => $ordered, 'proofs' => $proofs,
            'affinity_baseline_revision' => $metadata['affinity_baseline_revision'],
            'type_baseline_revision' => $metadata['type_baseline_revision'],
        ];
    }


    /** Checks a surviving exact played row independently of the client envelope. */
    private static function isPlayed(?ContextEvent $event, string $playthrough, int $message): bool
    {
        $meta = $event?->getContextMetadata() ?? [];

        return $event !== null && $event->getPlaythroughId() === $playthrough && $event->getEventType() === 'dialogue'
            && $event->getDialogueStatus() === 'spoken' && ($meta['message_id'] ?? null) === $message
            && ($meta['speech_confirmation'] ?? null) === 'confirmed' && ($meta['reason'] ?? null) === 'played';
    }

    /** Matches only the two role-labelled direct participants already recorded at publication. */
    private static function hasDirectParties(ContextEvent $event, RelationshipPair $pair, string $speakerSide): bool
    {
        $source = $speakerSide === 'source' ? 'speaker' : 'listener';
        $target = $source === 'speaker' ? 'listener' : 'speaker';

        return self::partyMatches($event, $source, $pair->source)
            && self::partyMatches($event, $target, $pair->targetId);
    }

    /** Requires the original typed or PTT context line for a playthrough-player target. */
    private static function originalInput(string $playthrough, ?string $request, ?string $chain, RelationshipPublishedOrigin $origin): string|false|null
    {
        if ($origin->inputEvent === null) {
            return null;
        }
        $input = ContextEvent::find($origin->inputEvent);
        $payload = $input?->getPayload() ?? [];
        $meta = $input?->getContextMetadata() ?? [];

        return $input !== null && $input->getEventType() === 'dialogue' && $input->getDialogueStatus() === 'spoken'
            && $input->getPlaythroughId() === $playthrough && $input->getRequestId() === $request
            && $input->getChainId() === $chain && ($meta['speech_confirmation'] ?? null) === 'confirmed'
            && ($meta['reason'] ?? null) === 'player_input' && in_array($payload['input_mode'] ?? null, ['standard', 'voice'], true)
            && is_string($payload['text'] ?? null) && $payload['text'] !== '' && hash('sha256', $payload['text']) === $origin->inputHash
            && self::partyMatches($input, 'speaker', null) && self::partyMatches($input, 'listener', $origin->pair->source)
            ? $payload['text']
            : false;
    }

    /** Null denotes the typed playthrough player role, never an unresolved NPC. */
    private static function partyMatches(ContextEvent $event, string $role, ?int $npc): bool
    {
        $parties = array_values(array_filter($event->getCharactersPresent(), static fn (mixed $party): bool => is_array($party) && ($party['role'] ?? null) === $role));
        if (count($parties) !== 1) {
            return false;
        }

        return $npc === null
            ? ($parties[0]['player'] ?? null) === true && !isset($parties[0]['character_id'])
            : ($parties[0]['character_id'] ?? null) === $npc && !isset($parties[0]['player']);
    }
}
