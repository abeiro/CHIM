<?php

/**
 * core()->relationship(): reads and changes how one NPC sees another NPC or the player.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Core;

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\RelationshipConfig;
use Chim\Lib\Logger;
use InvalidArgumentException;

final class RelationshipWriter
{
    private const MAX_DELTA = 20;
    private const MAX_AFFINITY = 100;
    private const MAX_REASON_LENGTH = 200;
    // The six fields an edit must carry, as the relationship editor sends them.
    private const FIELDS = ['relation_detail', 'custom_info', 'private_notes', 'automatic_updates_locked', 'baseline_affinity', 'baseline_type'];

    /**
     * Keeps the core service for the active playthrough and the plugin the writes are made for.
     *
     * @internal Built by core(); plugins never create it.
     */
    public function __construct(private readonly CoreService $core, private readonly string $pluginId)
    {
    }

    /**
     * Returns how $characterId sees $otherCharacterId (an NPC, or CoreService::PLAYER) now, or null when it cannot be read.
     *
     * - affinity: -100 to 100. type: a RelationshipConfig::TYPES value.
     * - learned and loaded: always false; nothing learns affinity any more, so these are the authored values.
     * - detail, customInfo: the authored texts.
     *
     * Private notes are never read. Null toward the player, who has no authored row, when no playthrough is active or
     * when a character does not exist.
     *
     * @return array{affinity: int, type: string, learned: bool, loaded: bool, detail: string, customInfo: string}|null
     * @throws InvalidArgumentException When the ids are the same or not characters.
     */
    public function get(int $characterId, int|string $otherCharacterId): ?array
    {
        if ($characterId < 1 || $otherCharacterId === $characterId
            || (is_int($otherCharacterId) && $otherCharacterId < 1) || (is_string($otherCharacterId) && $otherCharacterId !== CoreService::PLAYER)) {
            throw new InvalidArgumentException('A relationship needs an NPC and another NPC or CoreService::PLAYER.');
        }
        $playthrough = $this->core->playthrough();
        if ($playthrough === null) {
            return null;
        }
        if ($otherCharacterId === CoreService::PLAYER) {
            return null;
        }
        Database::boot();
        // The full read; private_notes is not returned.
        $read = RelationshipConfig::read($playthrough['id'], $characterId, $otherCharacterId);
        $config = $read['config'] ?? null;
        if (($read['outcome'] ?? null) !== RelationshipConfig::ACCEPTED || !is_array($config)) {
            return null;
        }

        return [
            'affinity' => (int) $config['baseline_affinity'],
            'type' => (string) $config['baseline_type'],
            'learned' => false,
            'loaded' => false,
            'detail' => (string) $config['relation_detail'],
            'customInfo' => (string) $config['custom_info'],
        ];
    }

    /**
     * Moves how $characterId sees $otherCharacterId (an NPC, or CoreService::PLAYER) by $delta, kept within -100 to 100.
     *
     * Toward an NPC it moves the authored baseline affinity at once. Toward the player nothing is stored, so it
     * returns null.
     *
     * Returns the new value, or null when the pair cannot be changed now: a character or the playthrough is missing
     * or a load holds it. The reason is written to the plugin's log.
     *
     * @throws InvalidArgumentException When $delta is outside -20 to 20, the ids are the same, or the reason is empty or too long.
     */
    public function adjust(int $characterId, int|string $otherCharacterId, int $delta, string $reason): ?int
    {
        if ($delta < -self::MAX_DELTA || $delta > self::MAX_DELTA) {
            throw new InvalidArgumentException('A relationship moves by -' . self::MAX_DELTA . ' to ' . self::MAX_DELTA . ' at a time.');
        }
        $reason = $this->checkedReason($characterId, $otherCharacterId, $reason);
        $result = $otherCharacterId === CoreService::PLAYER ? null
            : $this->updateNpcPair($characterId, $otherCharacterId, static fn (array $config): array => [
                'baseline_affinity' => max(-self::MAX_AFFINITY, min(self::MAX_AFFINITY, (int) $config['baseline_affinity'] + $delta)),
            ]);
        if ($result === null) {
            return null;
        }
        Logger::log(Logger::INFO, 'Plugin:' . $this->pluginId,
            "Relationship {$characterId} -> {$otherCharacterId} moved by {$delta} to {$result['affinity']}: {$reason}");

        return $result['affinity'];
    }

    /**
     * Sets the relationship type $characterId has toward $otherCharacterId (an NPC, or CoreService::PLAYER).
     *
     * Toward an NPC any RelationshipConfig::TYPES value becomes the authored baseline type at once. Toward the player
     * nothing is stored. Returns the type, or null when the pair cannot be changed now, as adjust().
     *
     * @throws InvalidArgumentException When the type is not a RelationshipConfig::TYPES value, the ids are the same, or the reason is empty or too long.
     */
    public function setType(int $characterId, int|string $otherCharacterId, string $type, string $reason): ?string
    {
        $reason = $this->checkedReason($characterId, $otherCharacterId, $reason);
        if (!in_array($type, RelationshipConfig::TYPES, true)) {
            throw new InvalidArgumentException('The type must be one of RelationshipConfig::TYPES.');
        }
        $result = $otherCharacterId === CoreService::PLAYER ? null
            : $this->updateNpcPair($characterId, $otherCharacterId, static fn (): array => ['baseline_type' => $type]);
        if ($result === null) {
            return null;
        }
        Logger::log(Logger::INFO, 'Plugin:' . $this->pluginId, "Relationship {$characterId} -> {$otherCharacterId} type set to {$type}: {$reason}");

        return $result['type'];
    }

    /**
     * Checks the pair and the reason shared by adjust() and setType(), and returns the trimmed reason.
     *
     * @throws InvalidArgumentException When the ids are the same or not characters, or the reason is empty or too long.
     */
    private function checkedReason(int $characterId, int|string $otherCharacterId, string $reason): string
    {
        if ($characterId < 1 || $otherCharacterId === $characterId
            || (is_int($otherCharacterId) && $otherCharacterId < 1) || (is_string($otherCharacterId) && $otherCharacterId !== CoreService::PLAYER)) {
            throw new InvalidArgumentException('A relationship needs an NPC and another NPC or CoreService::PLAYER.');
        }
        $reason = trim($reason);
        if ($reason === '' || mb_strlen($reason) > self::MAX_REASON_LENGTH) {
            throw new InvalidArgumentException('Give a reason of 1 to ' . self::MAX_REASON_LENGTH . ' characters.');
        }

        return $reason;
    }

    /**
     * Writes the fields $change returns over an NPC pair's authored row, retrying once on a concurrent edit.
     *
     * @param callable(array<string, mixed>): array<string, mixed> $change
     * @return array{affinity: int, type: string}|null
     */
    private function updateNpcPair(int $characterId, int $otherCharacterId, callable $change): ?array
    {
        $playthrough = $this->core->playthrough();
        if ($playthrough === null) {
            return null;
        }
        Database::boot();
        // A concurrent edit moves the revision; read again and retry once.
        for ($attempt = 0; $attempt < 2; $attempt++) {
            $read = RelationshipConfig::read($playthrough['id'], $characterId, $otherCharacterId);
            if (($read['outcome'] ?? null) !== RelationshipConfig::ACCEPTED || !is_array($read['config'] ?? null)) {
                return null;
            }
            $config = $read['config'];
            $fields = $change($config) + array_intersect_key($config, array_flip(self::FIELDS));
            $result = RelationshipConfig::update($playthrough['id'], $characterId, $otherCharacterId, $fields, (int) $config['revision']);
            if (($result['outcome'] ?? null) === RelationshipConfig::ACCEPTED) {
                return ['affinity' => (int) $fields['baseline_affinity'], 'type' => (string) $fields['baseline_type']];
            }
            if (($result['reason'] ?? null) !== 'stale_revision') {
                return null;
            }
        }

        return null;
    }
}
