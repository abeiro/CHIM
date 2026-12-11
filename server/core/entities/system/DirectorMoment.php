<?php

/**
 * Provides application-facing operations for the automatic director's moments.
 *
 * A moment is a quiet time the game reported. An offered moment may be turned
 * into one scene by the same load within its lifetime (api/v1/dialogue/PLAN.md,
 * "Automatic director").
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\DbManager\Dao\TriggerDAO;
use Chevo\Core\Entities\Base\AbstractDirectorMoment;

class DirectorMoment extends AbstractDirectorMoment
{
    public const OFFERED = TriggerDAO::OFFERED;
    public const CLAIMED = TriggerDAO::CLAIMED;
    public const DECLINED = TriggerDAO::DECLINED;

    /**
     * Stores one moment the director acted on (TriggerDAO::insertMoment()).
     *
     * @param list<array<string, mixed>> $roster
     */
    public static function store(
        string $id,
        string $playthroughId,
        string $sessionId,
        string $source,
        ?int $fireId,
        bool $judged,
        string $status,
        array $roster,
        ?string $direction,
        ?string $reason,
        int $lifetimeSeconds,
    ): void {
        TriggerDAO::insertMoment($id, $playthroughId, $sessionId, $source, $fireId, $judged, $status, $roster, $direction, $reason, $lifetimeSeconds);
    }

    /**
     * Whether this moment id was already used.
     */
    public static function exists(string $id): bool
    {
        return TriggerDAO::momentExists($id);
    }

    /**
     * The playthrough's moment counters (TriggerDAO::momentBudget()).
     *
     * @return array{since_last_scene: ?float, scenes_last_hour: int, judgements_last_hour: int}
     */
    public static function budget(string $playthroughId): array
    {
        return TriggerDAO::momentBudget($playthroughId);
    }

    /**
     * Claims an offered moment of the load once (TriggerDAO::claimMoment()).
     *
     * @return array{roster: list<array<string, mixed>>, direction: string, source: string, fire_id: ?int}|null
     */
    public static function claim(string $id, string $playthroughId, string $sessionId): ?array
    {
        return TriggerDAO::claimMoment($id, $playthroughId, $sessionId);
    }
}
