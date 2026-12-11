<?php

/**
 * Reads what really happened to an NPC's recent dialogue actions, for its next dialogue prompt.
 *
 * Two kinds of row are read, both from tables that already exist:
 * - the game's receipts (core_action_receipt): an action was sent, and the game applied, refused,
 *   cancelled, expired or failed it;
 * - unfulfilled intents (core_action_offer_capture.unfulfilled_intent): the model named an action on
 *   the player's direct line, the resolver ran, and no game action was sent.
 *
 * Only this NPC's rows of the request's own load session and of the last WINDOW_SECONDS are read,
 * at most MAX_RECEIPTS receipts and MAX_UNFULFILLED intents, oldest first. Receipts whose outcome is
 * unknown are left out: they say nothing the NPC could use. The read holds the active playthrough
 * while the load session and the pending line are still current, as NpcTaskReminders does, so a
 * stale load reads nothing. Nothing is written into history or memory, and no reply is created:
 * the rows are only shown to the model on the NPC's next ordinary turn.
 */
declare(strict_types=1);

namespace Chevo\Managers\ContextManager;

use Chevo\Core\Entities\System\ActionOfferCapture;
use Chevo\Core\Entities\System\ActionReceipt;
use Chevo\Core\Entities\System\Playthrough;
use DateInterval;
use DateTimeImmutable;
use DateTimeZone;
use Throwable;

final class NpcActionOutcomes
{
    /** How far back a row is still shown, in real seconds. */
    public const WINDOW_SECONDS = 600;

    /** The most receipts one prompt shows. */
    public const MAX_RECEIPTS = 4;

    /** The most unfulfilled intents one prompt shows. */
    public const MAX_UNFULFILLED = 2;

    /**
     * Returns the NPC's recent outcomes, oldest first, while this playthrough is active, its load is
     * $sessionId and $stillCurrent() holds; else [].
     *
     * Each row is either {kind: receipt, action, outcome, reason} or {kind: unfulfilled, intent}. Any
     * failure reads nothing, so dialogue goes on without the block.
     *
     * @param callable(): bool $stillCurrent
     * @return list<array<string, string|null>>
     */
    public static function read(string $playthroughId, mixed $sessionId, int $characterId, callable $stillCurrent, ?DateTimeImmutable $now = null): array
    {
        if (!is_string($sessionId) || $sessionId === '' || $characterId < 1) {
            return [];
        }
        $since = ($now ?? new DateTimeImmutable('now', new DateTimeZone('UTC')))
            ->sub(new DateInterval('PT' . self::WINDOW_SECONDS . 'S'));
        $session = strtolower($sessionId);
        try {
            $outcome = Playthrough::withActivePlaythrough($playthroughId, static fn (): array =>
                Playthrough::companionCommentSessionMatches($playthroughId, $sessionId) && $stillCurrent() === true
                    ? [
                        ActionReceipt::recentFor($playthroughId, $session, $characterId, $since, self::MAX_RECEIPTS + 4),
                        ActionOfferCapture::recentUnfulfilled($playthroughId, $session, $characterId, $since, self::MAX_UNFULFILLED),
                    ]
                    : [[], []]);
        } catch (Throwable $exception) {
            \Chevo\Lib\SoftFailure::log('NpcActionOutcomes', 'Reading recent action outcomes', $exception);
            return [];
        }
        [$receipts, $unfulfilled] = is_array($outcome['result'] ?? null) ? $outcome['result'] : [[], []];

        return self::merged($receipts, $unfulfilled);
    }

    /**
     * Keeps the usable rows within the limits and orders them oldest first.
     *
     * @param list<array{action: string, outcome: string, reason: ?string, created_at: DateTimeImmutable}> $receipts Newest first.
     * @param list<array{intent: string, created_at: DateTimeImmutable}> $unfulfilled Newest first.
     * @return list<array<string, string|null>>
     */
    public static function merged(array $receipts, array $unfulfilled): array
    {
        $rows = [];
        foreach ($receipts as $receipt) {
            if (count(array_filter($rows, static fn (array $row): bool => $row['kind'] === 'receipt')) >= self::MAX_RECEIPTS) {
                break;
            }
            if ($receipt['outcome'] === 'unknown') {
                continue;
            }
            $rows[] = ['kind' => 'receipt', 'action' => $receipt['action'], 'outcome' => $receipt['outcome'],
                'reason' => $receipt['reason'], 'at' => $receipt['created_at']];
        }
        foreach (array_slice($unfulfilled, 0, self::MAX_UNFULFILLED) as $intent) {
            $rows[] = ['kind' => 'unfulfilled', 'intent' => $intent['intent'], 'at' => $intent['created_at']];
        }
        usort($rows, static fn (array $a, array $b): int => $a['at'] <=> $b['at']);

        return array_map(static function (array $row): array {
            unset($row['at']);

            return $row;
        }, $rows);
    }
}
