<?php

/**
 * Decides whether a rule matches one situation: a recorded event or a quiet moment.
 *
 * A situation is plain data: the event payload (empty for a moment), the
 * character ids taking part (the roster for a moment), the location name and
 * the game hour. Matching reads nothing else and never throws: a missing field
 * or an unexpected type is simply no match.
 */
declare(strict_types=1);

namespace Chevo\Managers\TriggerManager;

final class TriggerConditions
{
    /**
     * Whether every condition and the scope of the rule hold for the situation.
     *
     * @param array<string, mixed> $rule A rule as TriggerRuleDefinition::normalize() returns it.
     * @param array<string, mixed> $payload
     * @param list<int> $characters
     */
    public static function matches(array $rule, array $payload, array $characters, ?string $location, ?int $hour): bool
    {
        $npc = $rule['npc_character_id'] ?? null;
        if (is_int($npc) && !in_array($npc, $characters, true)) {
            return false;
        }
        $place = $rule['location_text'] ?? null;
        if (is_string($place) && ($location === null || mb_stripos($location, $place) === false)) {
            return false;
        }
        $from = $rule['hour_from'] ?? null;
        $to = $rule['hour_to'] ?? null;
        if (is_int($from) && is_int($to) && ($hour === null || !self::inWindow($hour, $from, $to))) {
            return false;
        }
        foreach ($rule['conditions'] ?? [] as $condition) {
            if (!is_array($condition) || !self::holds($condition, $payload)) {
                return false;
            }
        }

        return true;
    }

    /**
     * Whether an hour is inside a window; a window whose first hour is later than its last wraps past midnight.
     */
    public static function inWindow(int $hour, int $from, int $to): bool
    {
        return $from <= $to ? $hour >= $from && $hour <= $to : $hour >= $from || $hour <= $to;
    }

    /**
     * Reads a dotted path in the payload; the second value says whether it was found.
     *
     * @param array<string, mixed> $payload
     * @return array{0: mixed, 1: bool}
     */
    public static function read(array $payload, string $path): array
    {
        $value = $payload;
        foreach (explode('.', $path) as $key) {
            if (!is_array($value) || !array_key_exists($key, $value)) {
                return [null, false];
            }
            $value = $value[$key];
        }

        return [$value, true];
    }

    /**
     * Whether one condition holds.
     *
     * @param array<string, mixed> $condition
     * @param array<string, mixed> $payload
     */
    private static function holds(array $condition, array $payload): bool
    {
        [$value, $found] = self::read($payload, (string) ($condition['path'] ?? ''));
        $op = $condition['op'] ?? null;
        if ($op === 'exists') {
            return $found && $value !== null;
        }
        if (!$found || $value === null || is_array($value)) {
            return false;
        }
        $expected = $condition['value'] ?? null;

        return match ($op) {
            'eq' => self::same($value, $expected),
            'ne' => !self::same($value, $expected),
            'contains' => is_string($value) && is_scalar($expected) && mb_stripos($value, (string) $expected) !== false,
            'in' => is_array($expected) && array_filter($expected, static fn (mixed $option): bool => self::same($value, $option)) !== [],
            'gt' => is_numeric($value) && (is_int($expected) || is_float($expected)) && (float) $value > (float) $expected,
            'lt' => is_numeric($value) && (is_int($expected) || is_float($expected)) && (float) $value < (float) $expected,
            default => false,
        };
    }

    /**
     * Equality for condition values: text without case, numbers by value, booleans exactly.
     */
    private static function same(mixed $value, mixed $expected): bool
    {
        if (is_bool($value) || is_bool($expected)) {
            return $value === $expected;
        }
        if (is_numeric($value) && (is_int($expected) || is_float($expected))) {
            return (float) $value === (float) $expected;
        }
        if (is_scalar($value) && is_scalar($expected)) {
            return mb_strtolower((string) $value) === mb_strtolower((string) $expected);
        }

        return false;
    }
}
