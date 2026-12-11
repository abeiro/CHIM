<?php

/**
 * Fires trigger rules for a recorded game event or a quiet moment.
 *
 * For each enabled rule of the trigger, in priority order: the scope and
 * conditions must match, the chance roll must pass, and the rule must be out
 * of its cooldown for the key its cooldown scope names. A fire is then stored
 * for the current load. A task fire runs at once; a speech fire waits for a
 * narrator trigger or a director moment (DirectorMoments). No model is asked.
 * afterEvent() never throws: a broken rule must never refuse a game event.
 */
declare(strict_types=1);

namespace Chevo\Managers\TriggerManager;

use Chevo\Core\DbManager\Dao\NpcTaskDAO;
use Chevo\Core\DbManager\Dao\TriggerDAO;
use Chevo\Core\Entities\System\ContextEvent;
use Chevo\Core\Entities\System\Playthrough;
use Chevo\Core\Entities\System\TriggerFire;
use Chevo\Core\Entities\System\TriggerRule;
use Chevo\Lib\Logger;
use Chevo\Lib\SoftFailure;
use Chevo\Managers\BglManager\BglNeeds;
use Closure;
use Throwable;

final class TriggerEngine
{
    /** @var Closure(int): bool */
    private Closure $roll;

    /** @var Closure(string, int, string): ?string */
    private Closure $assignTask;

    /**
     * @param (Closure(int): bool)|null $roll Whether a chance in percent hits; tests replace it.
     * @param (Closure(string, int, string): ?string)|null $assignTask Gives an NPC a task; returns null or the refusal reason.
     */
    public function __construct(?Closure $roll = null, ?Closure $assignTask = null)
    {
        $this->roll = $roll ?? static fn (int $chance): bool => $chance >= 100 || random_int(1, 100) <= $chance;
        $this->assignTask = $assignTask ?? self::assignReminder(...);
    }

    /**
     * Fires the rules watching this event's type; returns the stored fire ids. Never throws.
     *
     * Only events of the active playthrough's current load can fire, so an
     * event replayed from an older load does nothing.
     *
     * @return list<int>
     */
    public function afterEvent(ContextEvent $event): array
    {
        try {
            $rules = TriggerRule::enabledFor($event->getEventType());
            if ($rules === []) {
                return [];
            }
            $active = Playthrough::findActiveSession();
            if ($active === null || $active['playthrough_id'] !== $event->getPlaythroughId()) {
                return [];
            }
            $locationId = $event->getLocationId();
            $location = $locationId === null ? null : TriggerDAO::locationName($locationId);
            $characters = array_values(array_filter(array_map('intval', $event->characterIds()), static fn (int $id): bool => $id > 0));

            return $this->fire(
                $rules,
                $active['playthrough_id'],
                $active['session_id'],
                $event->getPayload(),
                $characters,
                $location,
                BglNeeds::hour($event->getGamets()),
                (int) $event->getId(),
            );
        } catch (Throwable $exception) {
            SoftFailure::log('TriggerEngine', 'Checking trigger rules for an event', $exception);

            return [];
        }
    }

    /**
     * Fires the idle rules for a quiet moment of a load; returns the stored fire ids.
     *
     * @param list<int> $characters The roster's character ids.
     * @return list<int>
     */
    public function forMoment(string $playthroughId, string $sessionId, array $characters, ?string $location, int $gamets): array
    {
        $rules = TriggerRule::enabledFor(TriggerRuleDefinition::IDLE);
        if ($rules === []) {
            return [];
        }

        return $this->fire($rules, $playthroughId, $sessionId, [], $characters, $location, BglNeeds::hour($gamets), null);
    }

    /**
     * Fires the matching rules of one situation.
     *
     * @param list<array<string, mixed>> $rules
     * @param array<string, mixed> $payload
     * @param list<int> $characters
     * @return list<int>
     */
    private function fire(
        array $rules,
        string $playthroughId,
        string $sessionId,
        array $payload,
        array $characters,
        ?string $location,
        ?int $hour,
        ?int $eventId,
    ): array {
        $fired = [];
        foreach ($rules as $rule) {
            if (!TriggerConditions::matches($rule, $payload, $characters, $location, $hour) || !($this->roll)((int) $rule['chance'])) {
                continue;
            }
            $character = $rule['npc_character_id'] ?? null;
            $task = $rule['action'] === TriggerRuleDefinition::NPC_TASK;
            $id = TriggerFire::record(
                (int) $rule['id'],
                (int) $rule['cooldown_seconds'],
                $playthroughId,
                $sessionId,
                self::cooldownKey($rule, $characters, $location),
                is_int($character) ? $character : null,
                $eventId,
                (string) $rule['action'],
                (string) $rule['action_text'],
                (int) $rule['priority'],
                (int) $rule['wait_seconds'],
                $task ? TriggerFire::DONE : TriggerFire::WAITING,
            );
            if ($id === null) {
                continue;
            }
            $fired[] = $id;
            Logger::log(Logger::INFO, 'TriggerEngine', sprintf('Rule %d fired (%s), fire %d', $rule['id'], $rule['action'], $id));
            if ($task && is_int($character)) {
                $refusal = ($this->assignTask)($playthroughId, $character, (string) $rule['action_text']);
                if ($refusal !== null) {
                    TriggerFire::settle($id, TriggerFire::DROPPED, $refusal);
                }
            }
        }

        return $fired;
    }

    /**
     * The key a rule's cooldown counts on: the rule, the NPC concerned, or the location.
     *
     * @param array<string, mixed> $rule
     * @param list<int> $characters
     */
    public static function cooldownKey(array $rule, array $characters, ?string $location): string
    {
        return match ($rule['cooldown_scope'] ?? 'rule') {
            'npc' => 'npc:' . (string) ($rule['npc_character_id'] ?? ($characters[0] ?? 'none')),
            'location' => 'location:' . mb_substr(mb_strtolower($location ?? 'none'), 0, 180),
            default => 'rule',
        };
    }

    /**
     * Gives the NPC a reminder task in this playthrough; returns null, or why it was refused.
     */
    private static function assignReminder(string $playthroughId, int $characterId, string $text): ?string
    {
        try {
            $result = NpcTaskDAO::assign($playthroughId, self::newUuid(), $characterId, [
                'format_version' => NpcTaskDAO::FORMAT_VERSION,
                'kind' => NpcTaskDAO::KIND_REMINDER,
                'text' => $text,
            ]);
        } catch (Throwable $exception) {
            SoftFailure::log('TriggerEngine', 'Assigning a rule task', $exception);

            return 'task_failed';
        }
        if (($result['outcome'] ?? null) === NpcTaskDAO::ACCEPTED) {
            return null;
        }
        $reason = $result['reason'] ?? 'task_refused';

        return is_string($reason) ? mb_substr($reason, 0, 200) : 'task_refused';
    }

    /**
     * A random lowercase version-4 UUID.
     */
    public static function newUuid(): string
    {
        $bytes = random_bytes(16);
        $bytes[6] = chr((ord($bytes[6]) & 0x0f) | 0x40);
        $bytes[8] = chr((ord($bytes[8]) & 0x3f) | 0x80);
        $hex = bin2hex($bytes);

        return substr($hex, 0, 8) . '-' . substr($hex, 8, 4) . '-' . substr($hex, 12, 4) . '-' . substr($hex, 16, 4) . '-' . substr($hex, 20);
    }
}
