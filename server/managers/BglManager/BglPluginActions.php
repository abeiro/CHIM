<?php

/**
 * Plugins' own Background Life actions: offered through bgl.actions.offer, run through bgl.action.chosen.
 *
 * offers() asks each plugin that declared bgl.actions.offer on its own (PluginHost::filterFor), so every offer keeps
 * its owner. Names core uses (CORE_NAMES) or another plugin offered first are dropped. promptText() lists the offers
 * for the model, chosen() reads the model's answer, and run() asks only the owner, which records what happened or
 * refuses. record() stores it as a bgl.action context event for the NPC and the partner CHIM knows, so both have it
 * in their history and memories, and queues bgl.event.recorded. Nothing here calls a model.
 */
declare(strict_types=1);

namespace Chim\Managers\BglManager;

use Chim\Core\Entities\System\ContextEvent;
use Chim\Lib\Logger;
use Chim\Managers\ContextManager\ContextEventType;
use Chim\Managers\PluginManager\Api\Hooks;
use Chim\Managers\PluginManager\Api\Payload\BglActionChosenPayload;
use Chim\Managers\PluginManager\Api\Payload\BglActionContext;
use Chim\Managers\PluginManager\Api\Payload\BglActionsPayload;
use Chim\Managers\PluginManager\CoreEvents;
use Chim\Managers\PluginManager\PluginHost;
use Chim\Managers\SentimentManager\SentimentManager;
use DateTimeImmutable;
use DateTimeZone;
use Throwable;

final class BglPluginActions
{
    // Every action name core's Background Life prompts or answers use; a plugin cannot offer one of them.
    public const CORE_NAMES = ['travel', 'stay', 'return_home', 'find', 'go_through', 'sell', 'buy', 'work', 'service', 'attack_npc', 'none', 'nothing'];

    public function __construct(private readonly ?PluginHost $host = null)
    {
    }

    /**
     * The CHIM relationship of $sourceId toward $targetId, as BglActionContext carries it, or null when the pair has
     * none or it cannot be read.
     *
     * @return array{kinship: ?string, labels: list<string>, feelings: array<string, int>, learned: bool}|null
     */
    public static function relationship(string $playthroughId, int $sourceId, int $targetId, int $gamets): ?array
    {
        try {
            $current = SentimentManager::currentTowardNpc($playthroughId, $sourceId, $targetId, $gamets);
        } catch (Throwable $exception) {
            Logger::log(Logger::INFO, 'BglPluginActions', "No relationship of {$sourceId} toward {$targetId}: {$exception->getMessage()}");

            return null;
        }
        if ($current === null) {
            return null;
        }
        $labels = [];
        foreach ($current['labels'] as $label) {
            if (is_array($label) && is_string($label['type'] ?? null) && $label['type'] !== '') {
                $labels[] = $label['type'];
            }
        }

        return [
            'kinship' => is_string($current['kinship'] ?? null) ? $current['kinship'] : null,
            'labels' => array_values(array_unique($labels)),
            'feelings' => array_map('intval', $current['vector']),
            'learned' => (bool) $current['learned'],
        ];
    }

    /**
     * Asks every plugin that declared bgl.actions.offer for its actions at this moment.
     *
     * @return list<array{plugin: string, name: string, description: string, arguments: array<string, string>}>
     */
    public function offers(BglActionContext $context): array
    {
        try {
            $host = $this->host ?? PluginHost::shared();
            if (!$host->isUsed(Hooks::BGL_ACTIONS_OFFER)) {
                return [];
            }
            $offers = [];
            $taken = self::CORE_NAMES;
            foreach ($host->idsUsing(Hooks::BGL_ACTIONS_OFFER) as $id) {
                $payload = $host->filterFor($id, Hooks::BGL_ACTIONS_OFFER, new BglActionsPayload($context));
                foreach ($payload->offers as $offer) {
                    if (in_array($offer['name'], $taken, true)) {
                        Logger::log(Logger::WARN, 'BglPluginActions', "Plugin {$id} offered the action {$offer['name']}, which is already taken; dropped.");
                        continue;
                    }
                    $taken[] = $offer['name'];
                    $offers[] = ['plugin' => $id] + $offer;
                }
            }

            return $offers;
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'BglPluginActions', 'Could not ask plugins for Background Life actions: ' . $exception->getMessage());

            return [];
        }
    }

    /**
     * The prompt lines that offer these actions, or '' when there are none.
     *
     * @param list<array{plugin: string, name: string, description: string, arguments: array<string, string>}> $offers
     */
    public static function promptText(array $offers): string
    {
        $lines = [];
        foreach ($offers as $offer) {
            $fields = ["\"name\": \"{$offer['name']}\""];
            foreach ($offer['arguments'] as $argument => $description) {
                $fields[] = "\"{$argument}\": \"...\" ({$description})";
            }
            $lines[] = '- {' . implode(', ', $fields) . '}: ' . $offer['description'];
        }

        return $lines === [] ? '' : "More actions fit here:\n" . implode("\n", $lines);
    }

    /**
     * The offer the model's answer chose, with the arguments it filled among those offered, or null.
     *
     * @param list<array{plugin: string, name: string, description: string, arguments: array<string, string>}> $offers
     * @return array{offer: array{plugin: string, name: string, description: string, arguments: array<string, string>}, arguments: array<string, string>}|null
     */
    public static function chosen(string $answer, array $offers): ?array
    {
        if ($offers === []) {
            return null;
        }
        $text = trim($answer);
        $start = strpos($text, '{');
        $end = strrpos($text, '}');
        $data = $start === false || $end === false || $end < $start ? null : json_decode(substr($text, $start, $end - $start + 1), true);
        $action = is_array($data) && is_array($data['action'] ?? null) ? $data['action'] : null;
        $name = is_string($action['name'] ?? null) ? mb_strtolower(trim($action['name'])) : null;
        foreach ($offers as $offer) {
            if ($offer['name'] !== $name) {
                continue;
            }
            $arguments = [];
            foreach (array_keys($offer['arguments']) as $argument) {
                $value = $action[$argument] ?? null;
                if (is_string($value) && trim($value) !== '') {
                    $arguments[$argument] = mb_substr(trim($value), 0, BglActionChosenPayload::MAX_ARGUMENT);
                }
            }

            return ['offer' => $offer, 'arguments' => $arguments];
        }

        return null;
    }

    /**
     * Asks the offer's owner to carry out the chosen action.
     *
     * @param array{plugin: string, name: string} $offer
     * @param array<string, string> $arguments
     * @return array{text: ?string, reason: ?string} The line to record, or the reason nothing is.
     */
    public function run(BglActionContext $context, array $offer, array $arguments): array
    {
        try {
            $host = $this->host ?? PluginHost::shared();
            if (!$host->isUsedBy($offer['plugin'], Hooks::BGL_ACTION_CHOSEN)) {
                return ['text' => null, 'reason' => 'not_declared'];
            }
            $result = $host->filterFor($offer['plugin'], Hooks::BGL_ACTION_CHOSEN,
                new BglActionChosenPayload($context, $offer['name'], $arguments));
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'BglPluginActions', "Plugin {$offer['plugin']} failed on {$offer['name']}: {$exception->getMessage()}");

            return ['text' => null, 'reason' => 'failed'];
        }
        if ($result->text !== null) {
            return ['text' => $result->text, 'reason' => null];
        }

        return ['text' => null, 'reason' => $result->refusal ?? 'no_answer'];
    }

    /**
     * Stores what happened as a bgl.action event for the NPC and the partner CHIM knows, and returns its id.
     *
     * @param array{plugin: string, name: string} $offer
     * @param array<string, string> $arguments
     */
    public static function record(BglActionContext $context, array $offer, array $arguments, string $text, ?int $runId): int
    {
        $characters = [['character_id' => $context->characterId, 'role' => 'actor']];
        if ($context->partnerCharacterId !== null && $context->partnerCharacterId !== $context->characterId) {
            $characters[] = ['character_id' => $context->partnerCharacterId, 'role' => 'partner'];
        }
        $event = ContextEvent::record(
            $context->playthroughId,
            ContextEventType::BglAction->value,
            $context->gamets,
            $context->gametm,
            null,
            $characters,
            $context->locationId,
            [],
            [
                'text' => $text,
                'plugin' => $offer['plugin'],
                'action' => $offer['name'],
                'arguments' => (object) $arguments,
                'occasion' => $context->occasion,
                'partner' => $context->partnerName,
                'run_id' => $runId,
            ],
            ['source' => 'bgl-plugin-action'],
            null,
            null,
            new DateTimeImmutable('now', new DateTimeZone('UTC'))
        );
        CoreEvents::bglRecorded($event);

        return (int) $event->getId();
    }
}
