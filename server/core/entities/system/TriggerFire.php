<?php

/**
 * Provides application-facing operations for the fires of trigger rules.
 *
 * A fire belongs to one load. Speech fires wait for a director moment or a
 * narrator trigger; task fires are done at once (managers/TriggerManager).
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\DbManager\Dao\TriggerDAO;
use Chevo\Core\Entities\Base\AbstractTriggerFire;

class TriggerFire extends AbstractTriggerFire
{
    public const WAITING = TriggerDAO::WAITING;
    public const USED = TriggerDAO::USED;
    public const DONE = TriggerDAO::DONE;
    public const DROPPED = TriggerDAO::DROPPED;

    /**
     * Stores a fire unless the rule is cooling down for this key (TriggerDAO::recordFire()).
     */
    public static function record(
        int $ruleId,
        int $cooldownSeconds,
        string $playthroughId,
        string $sessionId,
        string $cooldownKey,
        ?int $characterId,
        ?int $eventId,
        string $action,
        string $text,
        int $priority,
        int $waitSeconds,
        string $status = self::WAITING,
        ?string $reason = null,
    ): ?int {
        return TriggerDAO::recordFire(
            $ruleId, $cooldownSeconds, $playthroughId, $sessionId, $cooldownKey, $characterId, $eventId, $action, $text, $priority,
            $waitSeconds, $status, $reason
        );
    }

    /**
     * Sets the outcome of a fire whose action ran.
     */
    public static function settle(int $id, string $status, ?string $reason): void
    {
        TriggerDAO::settleFire($id, $status, $reason);
    }

    /**
     * The waiting fires of a load for these actions, best first (TriggerDAO::waitingFires()).
     *
     * @param list<string> $actions
     * @return list<array<string, mixed>>
     */
    public static function waiting(string $playthroughId, string $sessionId, array $actions): array
    {
        return TriggerDAO::waitingFires($playthroughId, $sessionId, $actions);
    }

    /**
     * Takes one waiting fire of the load; false when it is gone.
     */
    public static function use(int $id, string $playthroughId, string $sessionId, string $reason): bool
    {
        return TriggerDAO::useFire($id, $playthroughId, $sessionId, $reason);
    }

    /**
     * The newest fires and moments, for the activity list.
     *
     * @return array{fires: list<array<string, mixed>>, moments: list<array<string, mixed>>}
     */
    public static function recentActivity(int $limit): array
    {
        return TriggerDAO::recentActivity($limit);
    }
}
