<?php

/**
 * Works out the walk to a schedule entry from the NPC's previous stop, on the navmesh route Background Life travel uses.
 *
 * The previous stop is the enabled entry that arrives last before this one,
 * on the same day or the day before. The route is looked up every time it is
 * needed and never stored, so a new load order or graph can never leave an
 * old travel time behind. Places in the same town are "here" and need no
 * route. No route (no graph, different maps, a search that gave up, any
 * failure) is "unknown": the stored travel time is kept, never a straight-line
 * guess.
 */
declare(strict_types=1);

namespace Chim\Managers\ScheduleManager;

use Chim\Lib\SoftFailure;
use Chim\Managers\BglManager\BglDrive;
use Throwable;

final class ScheduleTravel
{
    public function __construct(private readonly BglDrive $drive = new BglDrive())
    {
    }

    /**
     * Returns the stop before an entry and the minutes free between its end and this arrival, or null when there is none.
     *
     * Only enabled entries count, other than $exceptId, that arrive on the same
     * day or the day before (wrapping midnight) on a day both entries happen.
     *
     * @param array{arrive_minute: int, recurrence?: string} $entry
     * @param list<array<string, mixed>> $items
     * @return array{item: array<string, mixed>, gap_minutes: int}|null
     */
    public static function previousStop(array $entry, array $items, ?int $exceptId): ?array
    {
        $rule = ScheduleRule::parse($entry['recurrence'] ?? 'daily');
        $best = null;
        $bestArrival = null;
        foreach ($items as $other) {
            if (!$other['enabled'] || ($exceptId !== null && (int) $other['schedule_id'] === $exceptId)) {
                continue;
            }
            // Shift -1 is the other entry on the day before; its arrival then counts 1440 minutes earlier.
            foreach ([0, -1] as $shift) {
                $arrival = $other['arrive_minute'] + $shift * ScheduleClock::MINUTES_PER_DAY;
                if ($arrival < $entry['arrive_minute'] && ($bestArrival === null || $arrival > $bestArrival)
                    && $rule->intersects(ScheduleRule::parse($other['recurrence'] ?? 'daily'), $shift)) {
                    $best = $other;
                    $bestArrival = $arrival;
                }
            }
        }

        return $best === null ? null
            : ['item' => $best, 'gap_minutes' => $entry['arrive_minute'] - $bestArrival - $best['duration_minutes']];
    }

    /**
     * Says how the walk from the previous stop fits an entry, or null when it has no previous stop.
     *
     * minutes is the route's walk in whole game minutes, null when the places
     * are in one town or no route is known. fits is null when no route is known.
     *
     * @param array<string, mixed> $entry
     * @param list<array<string, mixed>> $items
     * @return array{from_location_id: int, from: string, here: bool, minutes: int|null, gap_minutes: int, fits: bool|null}|null
     */
    public function fromPrevious(array $entry, array $items, ?int $exceptId): ?array
    {
        $previous = self::previousStop($entry, $items, $exceptId);
        if ($previous === null) {
            return null;
        }
        $fromId = (int) $previous['item']['destination_location_id'];
        $toId = (int) $entry['destination_location_id'];
        $travel = ['from_location_id' => $fromId, 'from' => 'the previous stop', 'here' => false, 'minutes' => null,
            'gap_minutes' => $previous['gap_minutes'], 'fits' => null];
        try {
            $travel['from'] = $this->drive->placeName($fromId) ?? $travel['from'];
            $town = $this->drive->townOf($toId);
            if ($fromId === $toId || ($town !== null && $this->drive->townOf($fromId) === $town)) {
                return ['here' => true, 'fits' => true] + $travel;
            }
            $route = $this->drive->route($fromId, $toId);
        } catch (Throwable $exception) {
            SoftFailure::log('ScheduleTravel', 'Reading a schedule route', $exception);

            return $travel;
        }
        if ($route === null) {
            return $travel;
        }
        $minutes = (int) ceil($route['hours'] * 60);

        return ['minutes' => $minutes,
            'fits' => $minutes <= ScheduleClock::TRAVEL_MAX_MINUTES && $minutes <= $previous['gap_minutes']] + $travel;
    }

    /**
     * Writes the walk for the editor and the prompt, e.g. "Route from Riverwood is ~10 h; not enough time after the previous stop."
     *
     * @param array{from: string, here: bool, minutes: int|null, gap_minutes: int} $travel
     */
    public static function describe(array $travel): string
    {
        if ($travel['here']) {
            return "Same town as the previous stop, {$travel['from']}.";
        }
        if ($travel['minutes'] === null) {
            return "Route from {$travel['from']} unknown.";
        }
        $text = "Route from {$travel['from']} is ~" . max(1, (int) round($travel['minutes'] / 60)) . ' h';
        if ($travel['minutes'] > ScheduleClock::TRAVEL_MAX_MINUTES) {
            return $text . '; longer than the 12 h travel limit.';
        }

        return $text . ($travel['minutes'] > $travel['gap_minutes'] ? '; not enough time after the previous stop.' : '.');
    }
}
