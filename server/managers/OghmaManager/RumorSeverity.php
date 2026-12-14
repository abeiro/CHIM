<?php

/**
 * The one severity table of Dynamic Oghma rumors: how far a rumor travels and how long it lives, and the score
 * points a trigger gives a happening.
 *
 * | Severity  | Reach                                    | Lifetime |
 * |-----------|------------------------------------------|----------|
 * | minor     | the witnesses                            | 2 days   |
 * | notable   | + the hold and the person's factions     | 7 days   |
 * | major     | + the neighbouring holds                 | 30 days  |
 * | legendary | + all of Skyrim (unless common_days is 0)| 90 days, then lore for good |
 *
 * A legendary rumor leaves the rumors section after 90 days but stays in its
 * articles' text. Other rumors are deleted RETIRE_AFTER_DAYS after they end.
 *
 * A trigger scores the happening (SCORE_* points); the score gives the rule
 * severity. The rumor judge may confirm or change it; without a judge the
 * rule severity stands. Constants for now; the owner may move them to
 * settings later. Nothing here reads or writes the database.
 */
declare(strict_types=1);

namespace Chim\Managers\OghmaManager;

use Chim\Managers\WorldManager\WorldManager;

final class RumorSeverity
{
    public const MINOR = 'minor';
    public const NOTABLE = 'notable';
    public const MAJOR = 'major';
    public const LEGENDARY = 'legendary';

    // Game days a rumor is told as news, by severity. A legendary rumor then stays in its articles as lore for good.
    public const LIFETIME_DAYS = [self::MINOR => 2, self::NOTABLE => 7, self::MAJOR => 30, self::LEGENDARY => 90];

    // Game days after a rumor stops being told before the gameplay worker deletes it (never a legendary one).
    public const RETIRE_AFTER_DAYS = 90;

    // The rumor steps each severity may take after the witnesses.
    private const STEPS = [
        self::MINOR => [],
        self::NOTABLE => [OghmaGameplayRules::STEP_HOLD, OghmaGameplayRules::STEP_FACTION],
        self::MAJOR => [OghmaGameplayRules::STEP_HOLD, OghmaGameplayRules::STEP_FACTION, OghmaGameplayRules::STEP_NEIGHBOUR],
        self::LEGENDARY => [OghmaGameplayRules::STEP_HOLD, OghmaGameplayRules::STEP_FACTION, OghmaGameplayRules::STEP_NEIGHBOUR,
            OghmaGameplayRules::STEP_COMMON],
    ];

    // The lowest score of each severity above minor.
    private const THRESHOLDS = [self::LEGENDARY => 9, self::MAJOR => 6, self::NOTABLE => 3];

    // Score points. A happening's base by trigger, then what makes it bigger news.
    public const SCORE_DEATH = 2;
    public const SCORE_MURDER = 3;
    public const SCORE_CRIME = 1;
    public const SCORE_ASSAULT = 2;
    public const SCORE_FIGHT = 1;
    public const SCORE_FOLLOWER = 1;
    public const SCORE_FAMOUS = 7;
    public const SCORE_SETTLEMENT = 1;
    public const SCORE_WITNESSED = 1;
    public const SCORE_CROWD = 1;
    public const CROWD = 3;
    public const SCORE_BOUNTY = 1;
    public const SCORE_BIG_BOUNTY = 2;
    public const BOUNTY = 40;
    public const BIG_BOUNTY = 1000;

    /**
     * Returns the severity of a score.
     */
    public static function fromScore(int $score): string
    {
        foreach (self::THRESHOLDS as $severity => $lowest) {
            if ($score >= $lowest) {
                return $severity;
            }
        }

        return self::MINOR;
    }

    /**
     * Tells whether a value is one of the severities.
     */
    public static function isSeverity(mixed $value): bool
    {
        return is_string($value) && isset(self::LIFETIME_DAYS[$value]);
    }

    /**
     * Returns the game time a rumor of this severity, heard from $gamets on, stops being told.
     */
    public static function expires(int $gamets, string $severity): int
    {
        return $gamets + (self::LIFETIME_DAYS[$severity] ?? self::LIFETIME_DAYS[self::MINOR]) * WorldManager::GAMETS_PER_DAY;
    }

    /**
     * Returns the steps of a full spread plan a severity may take; minor keeps a rumor with its witnesses.
     *
     * @param array<string, mixed> $plan
     * @return array<string, mixed>
     */
    public static function capPlan(array $plan, string $severity): array
    {
        return array_intersect_key($plan, array_flip(self::STEPS[$severity] ?? []));
    }

    /**
     * Returns the points a happening's witnesses give: one for being seen, one more for a crowd.
     */
    public static function witnessPoints(int $witnesses): int
    {
        return ($witnesses >= 1 ? self::SCORE_WITNESSED : 0) + ($witnesses >= self::CROWD ? self::SCORE_CROWD : 0);
    }

    /**
     * Returns the points a crime's bounty gives.
     */
    public static function bountyPoints(?int $bountyDelta): int
    {
        return match (true) {
            $bountyDelta === null => 0,
            $bountyDelta >= self::BIG_BOUNTY => self::SCORE_BIG_BOUNTY,
            $bountyDelta >= self::BOUNTY => self::SCORE_BOUNTY,
            default => 0,
        };
    }
}
