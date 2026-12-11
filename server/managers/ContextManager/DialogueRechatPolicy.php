<?php

/**
 * Freezes a profile's Rechat follow-up budget into a root request, and reads it back.
 *
 * Two optional values of the answering NPC's effective profile shape one exchange:
 * - a follow-up cap (0 stops every follow-up);
 * - a chance, a whole percentage from 0 to 100 (0 stops every follow-up; absent means 100).
 *
 * The chance is rolled once per exchange, when the root is admitted: up to the
 * smaller finite cap, one independent roll per follow-up, stopping at the first
 * that fails. The root reply never depends on any of it. HerikaServer rolled
 * after selecting the first follow-up responder. Chevo freezes the budget
 * earlier, using the NPC that answers the player's line.
 *
 * The result is stored once in the server-owned root request JSON as
 * rechat_turns_allowed (0 means none). The game's rechat_max_turns stays an
 * independent hard maximum, checked by DialogueRechat::isLastTurn(). An NPC
 * with neither effective value stores nothing, so its exchanges behave exactly as before.
 *
 * Both are global and profile settings (ConfigManager::RECHAT_FOLLOW_UP_LIMIT and
 * RECHAT_FOLLOW_UP_CHANCE): the NPC's profile, else the NPC defaults profile, else Global.
 */
declare(strict_types=1);

namespace Chevo\Managers\ContextManager;

use Chevo\Managers\ConfigManager\ConfigManager;
use InvalidArgumentException;

final class DialogueRechatPolicy
{
    /** Root request field: follow-ups granted to the exchange; 0 means none. Absent means no profile budget. */
    public const TURNS_FIELD = 'rechat_turns_allowed';

    private function __construct()
    {
    }

    /**
     * Returns the fields to store with a newly admitted root, rolling its chance now.
     *
     * Call once, under the dialogue lock, after the root's listener resolved to the exact active audience NPC.
     *
     * @param int $clientCap The validated rechat_max_turns; 0 means no limit.
     * @param int $characterId The NPC answering the root line, whose effective profile is read.
     * @param (callable(int, int): int)|null $roll Returns a whole number in the inclusive range; random_int by default.
     * @return array{rechat_turns_allowed?: int} Nothing when the profile sets nothing or leaves the exchange unbounded.
     */
    public static function snapshot(int $clientCap, int $characterId, ?callable $roll = null): array
    {
        if ($clientCap < 0) {
            throw new InvalidArgumentException('Invalid Rechat turn limit.');
        }
        $config = new ConfigManager();
        $profileCap = self::setting($config, ConfigManager::RECHAT_FOLLOW_UP_LIMIT, $characterId);
        $chance = self::setting($config, ConfigManager::RECHAT_FOLLOW_UP_CHANCE, $characterId);
        if ($profileCap === null && $chance === null) {
            return [];
        }
        $allowed = self::granted(self::cap($clientCap, $profileCap), $chance, $roll ?? random_int(...));

        // An unbounded result is left to the game's 0, which already means no limit.
        return $allowed === null ? [] : [self::TURNS_FIELD => $allowed];
    }

    /**
     * Returns the follow-ups a stored root's profile budget allows, or null when the root has none.
     *
     * A malformed stored value allows none, so a damaged root cannot open an unbounded exchange.
     */
    public static function budget(array $root): ?int
    {
        $payload = $root['request_payload'] ?? null;
        if (!is_array($payload) || !array_key_exists(self::TURNS_FIELD, $payload)) {
            return null;
        }
        $allowed = $payload[self::TURNS_FIELD];

        return is_int($allowed) && $allowed >= 0 ? $allowed : 0;
    }

    /**
     * Reads one setting for the NPC, or null when no profile level sets it.
     *
     * ConfigManager skips an out-of-range stored value, so only a declared, valid value is returned.
     */
    private static function setting(ConfigManager $config, string $key, int $characterId): ?int
    {
        $value = $config->explain($key, $characterId)['value'];

        return is_int($value) ? $value : null;
    }

    /** Returns the smaller finite cap, or null when neither the game nor the profile sets one. */
    private static function cap(int $clientCap, ?int $profileCap): ?int
    {
        $client = $clientCap === 0 ? null : $clientCap;
        if ($profileCap === null || $client === null) {
            return $profileCap ?? $client;
        }

        return min($client, $profileCap);
    }

    /**
     * Rolls the follow-ups granted: consecutive successful rolls, up to the cap when there is one.
     *
     * Returns null for an unbounded exchange, which needs no cap and a certain chance.
     *
     * @param callable(int, int): int $roll
     */
    private static function granted(?int $cap, ?int $chance, callable $roll): ?int
    {
        $chance ??= 100;
        if ($chance === 100) {
            return $cap;
        }
        $granted = 0;
        // With no cap this ends at the first failed roll, which a chance below 100 reaches with certainty.
        while (($cap === null || $granted < $cap) && $chance > 0 && $roll(1, 100) <= $chance) {
            $granted++;
        }

        return $granted;
    }
}
