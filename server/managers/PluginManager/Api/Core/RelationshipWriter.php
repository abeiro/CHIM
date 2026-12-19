<?php

/**
 * core()->relationship(): reads and changes how one NPC sees another NPC or the player.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Core;

use Chim\Core\DbManager\Dao\RelationshipCheckpointDAO;
use Chim\Core\DbManager\Database;
use Chim\Core\Entities\Relationships\RelationshipPair;
use Chim\Core\Entities\Relationships\RelationshipProposal;
use Chim\Core\Entities\System\Playthrough;
use Chim\Core\Entities\System\RelationshipConfig;
use Chim\Core\Entities\System\RelationshipSession;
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
     * - learned: whether the relationships worker has moved the pair since its authored values.
     * - detail, customInfo: the authored texts; always '' for the player, who has no authored row.
     * - loaded: false while no relationship checkpoint is applied for the active playthrough; affinity and type are then
     *   the authored values only.
     *
     * Private notes are never read. Null when no playthrough is active or a character does not exist.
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
        Database::boot();
        // The active checkpoint holds what the relationships worker learned for every pair of the playthrough.
        $snapshot = (new RelationshipCheckpointDAO(Database::getEntityManager()->getConnection()))
            ->playerAttitudeSnapshot($playthrough['id'], $characterId);
        if (!$snapshot['source_character']) {
            return null;
        }
        $checkpoint = $snapshot['active'] ? $snapshot['checkpoint'] : null;
        if ($otherCharacterId === CoreService::PLAYER) {
            // A player pair has no authored row: its baseline is neutral at revision 0, as in RelationshipSession.
            $config = ['baseline_affinity' => RelationshipConfig::DEFAULT_AFFINITY, 'baseline_type' => RelationshipConfig::DEFAULT_TYPE,
                'affinity_baseline_revision' => 0, 'type_baseline_revision' => 0, 'relation_detail' => '', 'custom_info' => ''];
            $pair = new RelationshipPair($characterId, 'player', null);
        } else {
            // The full read gives the baseline revisions the learned state is checked against; private_notes is not returned.
            $read = RelationshipConfig::read($playthrough['id'], $characterId, $otherCharacterId);
            $config = $read['config'] ?? null;
            if (($read['outcome'] ?? null) !== RelationshipConfig::ACCEPTED || !is_array($config)) {
                return null;
            }
            $pair = new RelationshipPair($characterId, 'npc', $otherCharacterId);
        }
        $affinity = (int) $config['baseline_affinity'];
        $type = (string) $config['baseline_type'];
        $effective = ($checkpoint?->pairs[$pair->key()] ?? null)?->effective(
            $affinity, $type, (int) $config['affinity_baseline_revision'], (int) $config['type_baseline_revision']
        );

        return [
            'affinity' => (int) ($effective['affinity'] ?? $affinity),
            'type' => (string) ($effective['type'] ?? $type),
            'learned' => $effective !== null && $effective !== ['affinity' => $affinity, 'type' => $type],
            'loaded' => $checkpoint !== null,
            'detail' => (string) $config['relation_detail'],
            'customInfo' => (string) $config['custom_info'],
        ];
    }

    /**
     * Moves how $characterId sees $otherCharacterId (an NPC, or CoreService::PLAYER) by $delta, kept within -100 to 100.
     *
     * Toward an NPC it moves the authored baseline affinity at once. Toward the player it offers the change through
     * the save checkpoints dialogue evaluation uses: the game applies it after the next fully spoken reply and keeps it
     * with the save, and get() shows it from then on.
     *
     * Returns the new value (toward the player: the value once applied), or null when the pair cannot be changed now: a
     * character or the playthrough is missing, a load holds it, or toward the player no relationship load is qualified,
     * another change still waits for the game, or the NPC is locked against automatic changes. The reason is written
     * to the plugin's log.
     *
     * @throws InvalidArgumentException When $delta is outside -20 to 20, the ids are the same, or the reason is empty or too long.
     */
    public function adjust(int $characterId, int|string $otherCharacterId, int $delta, string $reason): ?int
    {
        if ($delta < -self::MAX_DELTA || $delta > self::MAX_DELTA) {
            throw new InvalidArgumentException('A relationship moves by -' . self::MAX_DELTA . ' to ' . self::MAX_DELTA . ' at a time.');
        }
        $reason = $this->checkedReason($characterId, $otherCharacterId, $reason);
        if ($otherCharacterId === CoreService::PLAYER) {
            $result = $this->offerTowardPlayer($characterId, $delta, null);
        } else {
            $result = $this->updateNpcPair($characterId, $otherCharacterId, static fn (array $config): array => [
                'baseline_affinity' => max(-self::MAX_AFFINITY, min(self::MAX_AFFINITY, (int) $config['baseline_affinity'] + $delta)),
            ]);
        }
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
     * the type is neutral, grateful or suspicious, the types dialogue evaluation learns, and it is offered and applied
     * like adjust(). Returns the type, or null when the pair cannot be changed now, as adjust().
     *
     * @throws InvalidArgumentException When the type is not allowed for that pair, the ids are the same, or the reason is empty or too long.
     */
    public function setType(int $characterId, int|string $otherCharacterId, string $type, string $reason): ?string
    {
        $reason = $this->checkedReason($characterId, $otherCharacterId, $reason);
        if ($otherCharacterId === CoreService::PLAYER) {
            if ($type !== RelationshipConfig::DEFAULT_TYPE && !in_array($type, RelationshipProposal::AUTOMATIC_TYPES, true)) {
                throw new InvalidArgumentException('The type toward the player is neutral, grateful or suspicious.');
            }
            $result = $this->offerTowardPlayer($characterId, 0, $type);
        } else {
            if (!in_array($type, RelationshipConfig::TYPES, true)) {
                throw new InvalidArgumentException('The type must be one of RelationshipConfig::TYPES.');
            }
            $result = $this->updateNpcPair($characterId, $otherCharacterId, static fn (): array => ['baseline_type' => $type]);
        }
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
     * Offers a change toward the player under the active playthrough's dialogue lock; null when none can be offered.
     *
     * @return array{affinity: int, type: string}|null
     */
    private function offerTowardPlayer(int $characterId, int $delta, ?string $type): ?array
    {
        $playthrough = $this->core->playthrough();
        if ($playthrough === null) {
            return null;
        }
        Database::boot();
        // The same lock dialogue takes when it accepts or publishes an offer.
        $saved = Playthrough::withActivePlaythrough(
            $playthrough['id'],
            static fn (): ?array => RelationshipSession::offerPluginChange($playthrough['id'], $characterId, $delta, $type),
            serializeDialogue: true
        );

        return ($saved['outcome'] ?? null) === Playthrough::ACCEPTED && is_array($saved['result'] ?? null) ? $saved['result'] : null;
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
