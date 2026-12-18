<?php

/**
 * llm(): lets a plugin call one of the user's chat connectors.
 *
 * The call blocks until the reply is complete, so it belongs in workers, routes and
 * deferred hooks. Inside a filter, event or action the game waits on it throws a LogicException. It uses core's fallback order:
 * the chosen connector first, then the Global dialogue fallback connector once.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api;

use Chim\Core\DbManager\Database;
use Chim\Drivers\Llm\LLMFailover;
use Chim\Drivers\Llm\LLMRequest;
use Chim\Drivers\Llm\Logging\DatabaseLlmRequestRecorder;
use Chim\Managers\CharacterManager\NpcDialogueModel;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\PluginManager\PluginHost;
use Closure;
use InvalidArgumentException;
use LogicException;
use Throwable;

final class LlmService
{
    private const ROLES = ['system', 'user', 'assistant'];
    private const OPTIONS = ['max_tokens', 'temperature', 'json'];
    private const MAX_TOKENS = 32000;
    private const TOTAL_TIMEOUT_SECONDS = 120.0;

    /**
     * @param Closure(string): int $connectorOf Returns the connector id an llm_connector setting holds; 0 means none.
     *
     * @internal Built by the plugin context; plugins call $context->llm().
     */
    public function __construct(private readonly string $pluginId, private readonly Closure $connectorOf)
    {
    }

    /**
     * Sends the messages to the connector the setting points at and returns the reply text.
     *
     * $connectorSetting names a setting of type llm_connector; null, or a setting holding 0, uses the Global dialogue
     * connector. Options: max_tokens (1 to 32000), temperature (0 to 2), json (ask for one JSON object).
     *
     * @param list<array{role: string, content: string}> $messages
     * @param array{max_tokens?: int, temperature?: float|int, json?: bool} $options
     * @throws InvalidArgumentException When a message, the setting or an option is not acceptable.
     * @throws LlmCallFailedException When the connector cannot be used or every route failed.
     * @throws LogicException When called inside a filter, event or action the game waits on.
     */
    public function chat(array $messages, ?string $connectorSetting = null, array $options = []): string
    {
        if (PluginHost::inSynchronousHook()) {
            throw new LogicException('llm()->chat() blocks for seconds, so it cannot run in a filter, event or action the game waits on.'
                . ' Call it from a deferred event, a worker or a route.');
        }
        if ($messages === [] || !array_is_list($messages)) {
            throw new InvalidArgumentException('chat() needs at least one message.');
        }
        foreach ($messages as $message) {
            if (!is_array($message) || !in_array($message['role'] ?? null, self::ROLES, true) || !is_string($message['content'] ?? null)) {
                throw new InvalidArgumentException('Every message needs a role (system, user or assistant) and a text content.');
            }
        }
        $unknown = array_diff(array_keys($options), self::OPTIONS);
        if ($unknown !== []) {
            throw new InvalidArgumentException('Unknown chat() option: ' . implode(', ', $unknown) . '.');
        }
        $providerOptions = [];
        if (array_key_exists('max_tokens', $options)) {
            if (!is_int($options['max_tokens']) || $options['max_tokens'] < 1 || $options['max_tokens'] > self::MAX_TOKENS) {
                throw new InvalidArgumentException('max_tokens is a whole number from 1 to ' . self::MAX_TOKENS . '.');
            }
            $providerOptions['max_tokens'] = $options['max_tokens'];
        }
        if (array_key_exists('temperature', $options)) {
            if ((!is_int($options['temperature']) && !is_float($options['temperature'])) || $options['temperature'] < 0 || $options['temperature'] > 2) {
                throw new InvalidArgumentException('temperature is a number from 0 to 2.');
            }
            $providerOptions['temperature'] = (float) $options['temperature'];
        }
        if (array_key_exists('json', $options) && !is_bool($options['json'])) {
            throw new InvalidArgumentException('json is true or false.');
        }
        $selected = $connectorSetting === null ? 0 : ($this->connectorOf)($connectorSetting);

        try {
            Database::boot();
            $connectorId = $selected > 0 ? $selected : NpcDialogueModel::connectorFor(null, NpcDialogueModel::activeMode())['connector_id'];
            $backup = (new ConfigManager())->get(ConfigManager::DIALOGUE_FALLBACK_CONNECTOR_ID);
            $request = new LLMRequest(
                messages: $messages,
                stream: false,
                jsonMode: ($options['json'] ?? false) === true,
                totalTimeout: self::TOTAL_TIMEOUT_SECONDS,
                options: $providerOptions,
                meta: ['purpose' => 'plugin:' . $this->pluginId, 'omit_payload_logs' => true],
            );
            $response = LLMFailover::forDialogue(
                is_int($connectorId) ? $connectorId : null,
                is_int($backup) ? $backup : null,
                new DatabaseLlmRequestRecorder()
            )->run($request, static fn (): Closure => static fn (): bool => true);
        } catch (Throwable $exception) {
            throw new LlmCallFailedException('The LLM call failed (' . $exception::class . ').', 0, $exception);
        }
        if ($response === null) {
            throw new LlmCallFailedException('The LLM call was cancelled.');
        }

        return $response->content;
    }
}
