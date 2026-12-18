<?php

/**
 * core()->quests(): reads the quest objectives the game showed the player, and the player's newest journal.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Core;

use Chim\Core\Entities\System\ContextEvent;
use Chim\Managers\ContextManager\QuestProgressText;
use InvalidArgumentException;

final class QuestReader
{
    private const MAX_LIMIT = 50;

    /**
     * Keeps the core service whose active playthrough every read uses.
     *
     * @internal Built by core(); plugins never create it.
     */
    public function __construct(private readonly CoreService $core)
    {
    }

    /**
     * Returns the newest objective updates, newest first: an objective shown as new, completed or failed.
     *
     * quest is the quest's name; plugin and baseId name the quest record. Updates the game sent without the journal's
     * wording are left out.
     *
     * @return list<array{eventId: int, gamets: int, quest: string, objective: string, state: string, plugin: string, baseId: string}>
     * @throws InvalidArgumentException When $limit is not 1 to 50.
     */
    public function recent(int $limit = 10): array
    {
        if ($limit < 1 || $limit > self::MAX_LIMIT) {
            throw new InvalidArgumentException('recent() reads 1 to ' . self::MAX_LIMIT . ' quest updates.');
        }
        $playthrough = $this->core->playthrough();
        if ($playthrough === null) {
            return [];
        }
        $updates = [];
        $events = ContextEvent::findHappened($playthrough['id'], $playthrough['gamets'], $playthrough['gametm'], null, $limit, ['quest.objective_displayed']);
        foreach ($events as $event) {
            $payload = $event->getPayload();
            $change = QuestProgressText::change($payload);
            if ($change === null) {
                continue;
            }
            $updates[] = [
                'eventId' => (int) $event->getId(),
                'gamets' => $event->getGamets(),
                'quest' => $change['name'],
                'objective' => $change['text'],
                'state' => $change['state'],
                'plugin' => (string) ($payload['plugin'] ?? ''),
                'baseId' => (string) ($payload['baseid'] ?? ''),
            ];
        }

        return $updates;
    }

    /**
     * Returns the player's quest journal as the game last sent it, or null when it sent none.
     *
     * active marks a tracked quest. complete is false when the game had more quests than it sends.
     *
     * @return array{gamets: int, complete: bool, quests: list<array{name: string, objectives: list<string>, active?: bool}>}|null
     */
    public function journal(): ?array
    {
        $playthrough = $this->core->playthrough();
        if ($playthrough === null) {
            return null;
        }
        $event = ContextEvent::findHappened($playthrough['id'], $playthrough['gamets'], $playthrough['gametm'], null, 1, ['quest.journal'])[0] ?? null;
        $payload = $event?->getPayload();
        if ($event === null || !is_array($payload['quests'] ?? null)) {
            return null;
        }

        return ['gamets' => $event->getGamets(), 'complete' => ($payload['complete'] ?? null) === true, 'quests' => array_values($payload['quests'])];
    }
}
