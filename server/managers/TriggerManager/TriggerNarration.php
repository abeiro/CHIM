<?php

/**
 * Hands a waiting narrator-line rule fire to the narrator's next random or bored line.
 *
 * The narrator's own switches, chance and busy checks still decide whether a
 * line runs at all; this only steers its content. claim() runs inside the
 * narrator's generation transaction as a savepoint and never throws: a
 * failure leaves the narrator's own prompt in place.
 */
declare(strict_types=1);

namespace Chevo\Managers\TriggerManager;

use Chevo\Core\DbManager\Dao\TriggerDAO;
use Chevo\Lib\SoftFailure;
use Throwable;

final class TriggerNarration
{
    /**
     * Takes the best waiting narrator-line fire of this load and returns its text, or null.
     */
    public static function claim(string $playthroughId, string $sessionId, string $operation): ?string
    {
        try {
            return TriggerDAO::claimBestWaiting(
                $playthroughId,
                $sessionId,
                TriggerRuleDefinition::NARRATOR_LINE,
                mb_substr('narrator ' . $operation, 0, 200)
            );
        } catch (Throwable $exception) {
            SoftFailure::log('TriggerNarration', 'Claiming a narrator rule line', $exception);

            return null;
        }
    }
}
