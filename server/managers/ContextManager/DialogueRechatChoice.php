<?php

/**
 * Compatibility for a Rechat exchange that was already stored with finished-playback reports.
 *
 * New exchanges never store rechat_completion and never advertise it. The game may still send the optional
 * boolean offer, and dialogue.spoken may still send a report shaped {"count": N}. Neither calls a connector
 * and neither starts a cooldown. A report continues an open exchange only when that exchange stored the
 * opt-in and the delivered line already advertised completion. The next speaker is the first NPC of the
 * usual DialogueRechat order. A speaker already stored on the reply stays the only accepted follow-up while
 * that NPC still qualifies; the report cannot name a different one. A stored speaker or end is not reserved again.
 */
declare(strict_types=1);

namespace Chevo\Managers\ContextManager;

use Chevo\Core\Entities\System\DialogueRequest;
use Chevo\Core\Entities\System\Npc;
use Chevo\Managers\ReferenceResolver\ReferenceResolution;

final class DialogueRechatChoice
{
    /** The game's offer on the root line, the stored opt-in and the completion report all use this name. */
    public const FIELD = 'rechat_completion';
    /** Where a reply's choice is kept in its stored request JSON. */
    public const STORED = 'rechat_choice';
    /** The answer that ends the exchange instead of naming a speaker. */
    public const END = 'end';
    private const MAX_NAME_LENGTH = 96;

    /** Tells whether an open exchange was stored with the retired completion opt-in. */
    public static function isUsed(array $root): bool
    {
        return ($root['request_payload'][self::FIELD] ?? null) === true
            && ($root['request_payload']['rechat_mode'] ?? null) === 'conversational';
    }

    /**
     * Returns the line count a completion report proves, or null when it does not name the sealed reply's final line.
     *
     * The report must be exactly {"count": N}, N must be the count sealed with the reply, and the reported line,
     * as the server delivered it, must be the last of those N lines.
     *
     * @param array|null $segment The checked dialogue.result of the reported line (DialogueRechat::receiptSegment()).
     */
    public static function completedCount(mixed $report, ?array $segment, mixed $seal): ?int
    {
        $count = is_array($report) && count($report) === 1 ? ($report['count'] ?? null) : null;
        $sealed = is_array($seal) ? ($seal['count'] ?? null) : null;
        if (!is_int($count) || $count < 1 || $count > DialogueRechat::MAX_SEGMENTS || $sealed !== $count
            || ($segment['segment']['count'] ?? null) !== $count || ($segment['segment']['index'] ?? null) !== $count - 1) {
            return null;
        }

        return $count;
    }

    /**
     * Checks a completion report and reserves the reply's one choice; returns the usual-order candidates, or null.
     *
     * Call it under the dialogue lock, for a report already found to name a delivered line of this exchange
     * that was not changed by the report (its start receipt was recorded before). The reported reply must be
     * the exchange's latest, sealed, with every line played, and not answered yet. Its hearers are narrowed to
     * those the report still names. With nobody left to answer, the exchange is closed here.
     *
     * @param array $receipt The validated report, with its session_id.
     * @param array $segment The checked dialogue.result of the reported line.
     * @param array<string, int>|null $hearers The report's hearers, already limited to the audience.
     * @return array{request_id: string, ordinal: int, hearers: array<string, int>, speaker: ?string, lines: list<string>,
     *     candidates: list<array{rid: string, character_id: int, name: ?string}>}|null
     */
    public static function reserve(array $receipt, array $root, array $segment, mixed $report, ?array $hearers): ?array
    {
        if (!self::isUsed($root) || $hearers === null) {
            return null;
        }
        $parent = $receipt + ['parent_request_id' => $receipt['request_id']];
        $reply = DialogueRechat::reply($parent, $root);
        if ($reply['state'] !== DialogueRechat::REPLY_PLAYED
            || self::completedCount($report, $segment, $reply['parent']->getRequestPayload()['rechat_seal'] ?? null) === null) {
            return null;
        }
        $reply['hearers'] = array_intersect_assoc($reply['hearers'], $hearers);
        $turn = DialogueRechat::eligible($parent, $root, $reply);
        // The end of the conversation and the last turn were already settled by the start receipts.
        if ($turn === null) {
            return null;
        }
        $reserved = DialogueRequest::reserveRechatChoice($receipt['request_id']);
        $stored = DialogueRequest::rechatChoice($receipt['request_id']);
        $state = is_array($stored) ? ($stored['state'] ?? null) : null;
        // A speaker or an end is already decided. A reservation left at "asking" can still be settled.
        if (!$reserved && $state !== 'asking') {
            return null;
        }
        if ($turn['actors'] === []) {
            DialogueRequest::settleRechatChoice($receipt['request_id'], ['state' => self::END]);
            DialogueRechat::close($receipt);

            return null;
        }
        $candidates = [];
        foreach ($turn['actors'] as $actor) {
            $candidates[] = ['rid' => $actor->rid, 'character_id' => (int) $actor->stableId, 'name' => self::name((int) $actor->stableId)];
        }

        return [
            'request_id' => $receipt['request_id'],
            'ordinal' => $turn['ordinal'],
            'hearers' => $reply['hearers'],
            'speaker' => self::name((int) $turn['speaker_id']),
            'lines' => $turn['lines'],
            'candidates' => $candidates,
        ];
    }

    /** The first offered NPC: the one DialogueRechat's usual order picks. */
    public static function usualSpeaker(array $offer): string
    {
        return $offer['candidates'][0]['rid'];
    }

    /**
     * Checks the exchange again and stores the answer; returns the NPC that speaks next, or null when the exchange ends.
     *
     * Call it under the dialogue lock. The reply must still be the open exchange's latest, fully played and holding
     * its reservation. The NPC must still qualify with the hearers the report named; when it no longer does, the
     * exchange ends rather than pass the turn to an NPC nobody picked. END ends it too.
     */
    public static function settle(array $receipt, array $offer, string $answer): ?ReferenceResolution
    {
        $root = DialogueRechat::root($receipt);
        $parent = $receipt + ['parent_request_id' => $offer['request_id']];
        $reply = $root === null ? null : DialogueRechat::reply($parent, $root);
        $stored = DialogueRequest::rechatChoice($offer['request_id']);
        if ($reply === null || $reply['state'] !== DialogueRechat::REPLY_PLAYED
            || !is_array($stored) || ($stored['state'] ?? null) !== 'asking') {
            return null;
        }
        $reply['hearers'] = array_intersect_assoc($reply['hearers'], $offer['hearers']);
        $turn = $answer === self::END ? null : DialogueRechat::eligible($parent, $root, $reply, 1, $answer);
        $chosen = $turn !== null && $turn['ordinal'] === $offer['ordinal'] ? ($turn['actors'][0] ?? null) : null;
        $choice = $chosen === null ? ['state' => self::END]
            : ['state' => 'speaker', 'rid' => $chosen->rid, 'character_id' => (int) $chosen->stableId];
        if (!DialogueRequest::settleRechatChoice($offer['request_id'], $choice) || $chosen === null) {
            DialogueRechat::close($receipt);

            return null;
        }

        return $chosen;
    }

    /**
     * Returns the stored speaker of the exchange's latest reply when it still qualifies, with the parent batch, or null.
     *
     * The follow-up claim of a chosen exchange uses it instead of DialogueRechat::next(): only the NPC settle() stored,
     * still among those that may answer now, is accepted, so every other NPC is refused.
     */
    public static function approved(array $input, array $root): ?array
    {
        $choice = DialogueRequest::rechatChoice($input['parent_request_id']);
        if (!is_array($choice) || ($choice['state'] ?? null) !== 'speaker' || !is_string($choice['rid'] ?? null)) {
            return null;
        }
        $turn = DialogueRechat::eligible($input, $root, null, 1, $choice['rid']);
        $actor = $turn['actors'][0] ?? null;

        return $actor !== null && $actor->stableId === ($choice['character_id'] ?? null) ? ['actor' => $actor] + $turn : null;
    }

    /** Returns an NPC's display name for the stored offer, or null when it has none that can be kept. */
    private static function name(int $characterId): ?string
    {
        $name = trim((string) Npc::findByCharacterId($characterId)?->getCanonicalName());

        return $name === '' || mb_strlen($name) > self::MAX_NAME_LENGTH || preg_match('/\p{Cc}/u', $name) !== 0 ? null : $name;
    }
}
