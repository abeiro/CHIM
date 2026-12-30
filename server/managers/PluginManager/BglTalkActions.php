<?php

/**
 * The plugin side of a Background Life conversation: actions plugins offer after a talk, and what they make happen.
 *
 * offers() asks every plugin that declared bgl.talk.actions what it offers the two NPCs, one plugin at a time,
 * and keeps the first plugin's offer when two use the same name. BglLifeWorker lists them in the talk's prompt.
 * When the model's answer names one, run() asks only the plugin that offered it (bgl.talk.action) and returns the
 * sentence it gave, or null. A plugin that fails is counted and left out like on any hook, and nothing here ever
 * fails the conversation.
 *
 * The relations of the pair, in both directions, come from the NPC to NPC sentiment rows (the biography seed's
 * relation text and the newest labels, such as Lover).
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager;

use Chim\Core\Entities\System\NpcSentiment;
use Chim\Lib\Logger;
use Chim\Managers\PluginManager\Api\Hooks;
use Chim\Managers\PluginManager\Api\Payload\BglTalkActionPayload;
use Chim\Managers\PluginManager\Api\Payload\BglTalkActionsPayload;
use Chim\Managers\SentimentManager\SentimentManager;
use Throwable;

final class BglTalkActions
{
    /**
     * What the plugins offer these two NPCs, by action name.
     *
     * @param array{characterId: int|null, name: string} $first
     * @param array{characterId: int|null, name: string} $second
     * @return array<string, array{plugin: string, description: string}>
     */
    public static function offers(string $playthroughId, int $gamets, array $first, array $second, ?string $place, ?int $locationId, ?PluginHost $host = null, ?bool $interior = null): array
    {
        $host ??= PluginHost::shared();
        $ids = $host->idsUsing(Hooks::BGL_TALK_ACTIONS);
        if ($ids === []) {
            return [];
        }
        $relations = self::relations($playthroughId, $first, $second, $gamets);
        $offers = [];
        foreach ($ids as $id) {
            try {
                $answer = $host->filterFor($id, Hooks::BGL_TALK_ACTIONS, new BglTalkActionsPayload($playthroughId, $gamets, $first, $second, $place, $locationId, $relations, [], $interior));
            } catch (Throwable $exception) {
                Logger::log(Logger::ERROR, 'Plugins', "Plugin '{$id}' could not offer talk actions: {$exception->getMessage()}");
                continue;
            }
            foreach ($answer->offered as $offer) {
                $offers[$offer['name']] ??= ['plugin' => $id, 'description' => $offer['description']];
            }
        }

        return $offers;
    }

    /**
     * Asks the plugin that offered the action what happened; the sentence, or null when nothing happened.
     *
     * @param array{plugin: string, description: string} $offer
     * @param array{characterId: int|null, name: string} $first
     * @param array{characterId: int|null, name: string} $second
     */
    public static function run(array $offer, string $action, ?string $reason, string $summary, string $playthroughId, int $gamets, array $first, array $second,
        ?string $place, ?int $locationId, ?PluginHost $host = null): ?string
    {
        $host ??= PluginHost::shared();
        try {
            $answer = $host->filterFor($offer['plugin'], Hooks::BGL_TALK_ACTION, new BglTalkActionPayload(
                $playthroughId, $gamets, $action, $first, $second, $place, $locationId, $summary, $reason
            ));
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'Plugins', "Plugin '{$offer['plugin']}' could not run talk action '{$action}': {$exception->getMessage()}");

            return null;
        }
        if ($answer->happened === null) {
            Logger::log(Logger::INFO, 'Plugins', "Talk action '{$action}' of '{$offer['plugin']}' did not happen" . ($answer->refusal === null ? '.' : " ({$answer->refusal})."));
        }

        return $answer->happened;
    }

    /**
     * How each of the two feels about the other, as stored: the seed's relation text and the newest labels.
     *
     * @param array{characterId: int|null, name: string} $first
     * @param array{characterId: int|null, name: string} $second
     * @return list<array{from: string, to: string, relation: string|null, labels: list<string>, kinship: string|null}>
     */
    public static function relations(string $playthroughId, array $first, array $second, int $gamets = 0): array
    {
        $relations = [];
        foreach ([[$first, $second], [$second, $first]] as [$from, $to]) {
            if ($from['characterId'] === null || $to['characterId'] === null) {
                continue;
            }
            try {
                $rows = NpcSentiment::latestTowardNpcs($playthroughId, $from['characterId']);
            } catch (Throwable) {
                continue;
            }
            foreach ($rows as $row) {
                if ((int) $row['target_character_id'] !== $to['characterId']) {
                    continue;
                }
                $relation = $row['state']['seed']['relation'] ?? null;
                $labels = [];
                foreach (is_array($row['labels'] ?? null) ? $row['labels'] : [] as $label) {
                    $name = is_array($label) ? ($label['type'] ?? null) : null;
                    if (is_string($name) && $name !== '') {
                        $labels[] = $name;
                    }
                }
                $kinship = null;
                try {
                    $current = SentimentManager::currentTowardNpc($playthroughId, $from['characterId'], $to['characterId'], $gamets);
                    $kinship = is_string($current['kinship'] ?? null) ? $current['kinship'] : null;
                } catch (Throwable) {
                    // Kinship is optional.
                }
                $relations[] = ['from' => $from['name'], 'to' => $to['name'], 'relation' => is_string($relation) && $relation !== '' ? $relation : null,
                    'labels' => $labels, 'kinship' => $kinship];
            }
        }

        return $relations;
    }
}
