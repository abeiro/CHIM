<?php

/**
 * core()->events(): reads the newest context events of the active playthrough, in the shape of game.event.recorded,
 * and the tags the plugin stored on events.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Core;

use Chim\Core\DbManager\Dao\PluginDataDAO;
use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\ContextEvent;
use InvalidArgumentException;

final class EventReader
{
    private const MAX_LIMIT = 100;

    /**
     * Keeps the core service whose active playthrough every read uses, and the plugin whose tags tags() reads.
     *
     * @internal Built by core(); plugins never create it.
     */
    public function __construct(private readonly CoreService $core, private readonly string $pluginId)
    {
    }

    /**
     * Returns the newest events up to now, newest first. Pending or cancelled dialogue and expired events are left out.
     *
     * @param list<string> $types Only these event types; [] means every type.
     * @param int|null $characterId Only events this character took part in.
     * @return list<array{eventId: int, playthroughId: string, eventType: string, gamets: int, charactersPresent: array,
     *     locationId: int|null, payload: array}>
     * @throws InvalidArgumentException When $limit is not 1 to 100 or a type is not a text.
     */
    public function recent(array $types = [], int $limit = 20, ?int $characterId = null): array
    {
        if ($limit < 1 || $limit > self::MAX_LIMIT) {
            throw new InvalidArgumentException('recent() reads 1 to ' . self::MAX_LIMIT . ' events.');
        }
        foreach ($types as $type) {
            if (!is_string($type) || $type === '') {
                throw new InvalidArgumentException('Each event type is a text.');
            }
        }
        $playthrough = $this->core->playthrough();
        if ($playthrough === null) {
            return [];
        }
        $events = ContextEvent::findHappened(
            $playthrough['id'], $playthrough['gamets'], $playthrough['gametm'], null, $limit, $types === [] ? null : array_values($types), $characterId
        );

        return array_map(static fn (ContextEvent $event): array => [
            'eventId' => (int) $event->getId(),
            'playthroughId' => $event->getPlaythroughId(),
            'eventType' => $event->getEventType(),
            'gamets' => $event->getGamets(),
            'charactersPresent' => array_values($event->getCharactersPresent()),
            'locationId' => $event->getLocationId(),
            'payload' => $event->getPayload(),
        ], $events);
    }

    /**
     * Returns the tags this plugin stored on an event with core()->tagEvent(), oldest first; [] when it has none.
     *
     * Other plugins' tags are never returned.
     *
     * @return list<string>
     */
    public function tags(int $eventId): array
    {
        if ($eventId < 1) {
            return [];
        }
        Database::boot();

        return PluginDataDAO::eventTags($this->pluginId, $eventId);
    }
}
