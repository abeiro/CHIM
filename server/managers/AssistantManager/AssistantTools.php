<?php

/**
 * The read-only tools of the distro assistant: DwemerDistro state, chevo settings, connectors and logs.
 *
 * Every tool validates its own arguments against an allowlist and returns
 * {summary, text}: a short line for the transcript and redacted, clipped data for the model. Nothing
 * here changes anything; changes are proposals (AssistantProposals). API key values are never read:
 * connectors report only whether a key badge is attached.
 */
declare(strict_types=1);

namespace Chevo\Managers\AssistantManager;

use Chevo\Core\Entities\System\LlmConnector;
use Chevo\Core\Entities\System\SttConnector;
use Chevo\Core\Entities\System\TtsConnector;
use Chevo\Lib\LogRedactor;
use Chevo\Lib\ServerBuild;
use Chevo\Lib\ServerLogTools;
use Chevo\Managers\ConfigManager\ConfigManager;
use InvalidArgumentException;

final class AssistantTools
{
    private const LOG_TOOLS = ['overview', 'read_log', 'trace_id', 'recent_llm_requests', 'llm_request'];

    /**
     * Describes every read tool for the system prompt.
     *
     * @return array<string, array{description: string, args: array<string, string>}>
     */
    public static function definitions(): array
    {
        return [
            'distro_status' => ['description' => 'DwemerDistro summary: installed servers, branches, services and their state.', 'args' => ['product' => 'optional: herika, stobe, dialectic, lorkhan or reign (CHIM 4 itself: chevo_server)']],
            'distro_health' => ['description' => 'Health checks of the distro or one server (ports, processes, database).', 'args' => ['product' => 'optional server id']],
            'distro_inventory' => ['description' => 'Installed components (TTS, STT, LLM helpers, MCP) with versions and ports.', 'args' => []],
            'service_list' => ['description' => 'Services the distro can report on, with their verbs.', 'args' => []],
            'service_status' => ['description' => 'Live state of one service (process, ports).', 'args' => ['service' => 'service id from service_list']],
            'distro_logs' => ['description' => 'Recent lines of a server, apache or postgres log, optionally filtered.', 'args' => ['source' => 'server id, apache or postgres', 'lines' => '1-200, default 60', 'query' => 'optional plain text filter']],
            'operation_targets' => ['description' => 'What the assistant could change in the distro (restart/start/stop/update targets) and what is unsupported.', 'args' => []],
            'chevo_settings' => ['description' => 'CHIM 4 server settings that matter for support: models per task, NPC/player TTS, STT, open mic, assistant settings.', 'args' => []],
            'chevo_connectors' => ['description' => 'Saved connectors of one kind with id, label, driver, model and endpoint host (never keys).', 'args' => ['kind' => 'llm, tts or stt']],
            'chevo_server' => ['description' => 'CHIM 4 server version and protocol.', 'args' => []],
            'server_logs' => ['description' => 'CHIM 4 server log tools: overview, read_log {log, lines, query}, trace_id {id}, recent_llm_requests, llm_request {id}.', 'args' => ['tool' => 'one of overview, read_log, trace_id, recent_llm_requests, llm_request', 'args' => 'object of that tool\'s arguments']],
            'chevo_pages' => ['description' => 'Where things are in the CHIM 4 web UI, to point the user at the right page.', 'args' => []],
        ];
    }

    /**
     * Runs one read tool and returns its transcript summary and model text.
     *
     * @param array<mixed> $args
     * @return array{summary: string, text: string}
     * @throws InvalidArgumentException For an unknown tool or bad arguments.
     */
    public static function call(string $tool, array $args): array
    {
        return match ($tool) {
            'distro_status' => self::distro('status', self::optionalProduct($args), 'distro status'),
            'distro_health' => self::distro('health', self::optionalProduct($args), 'distro health'),
            'distro_inventory' => self::distro('inventory', [], 'distro inventory'),
            'service_list' => self::distro('service', ['list'], 'service list'),
            'service_status' => self::distro('service', ['status', self::serviceId($args['service'] ?? null)], 'service ' . self::serviceId($args['service'] ?? null)),
            'distro_logs' => self::logs($args),
            'operation_targets' => self::targets(),
            'chevo_settings' => self::settings(),
            'chevo_connectors' => self::connectors($args['kind'] ?? null),
            'chevo_server' => ['summary' => 'CHIM 4 server version', 'text' => json_encode(ServerBuild::healthFields()['server'] ?? [], JSON_UNESCAPED_SLASHES) ?: '{}'],
            'server_logs' => self::serverLogs($args),
            'chevo_pages' => ['summary' => 'Page map', 'text' => self::pages()],
            default => throw new InvalidArgumentException('Unknown tool.'),
        };
    }

    /**
     * Runs a ddistro read.
     *
     * @param list<string> $rest
     * @return array{summary: string, text: string}
     */
    private static function distro(string $command, array $rest, string $summary): array
    {
        if (!DistroCli::available()) {
            return ['summary' => ucfirst($summary) . ' (DwemerDistro tools not found)', 'text' => 'DwemerDistro Core tools are not installed here, so distro state cannot be read. Answer from the CHIM 4 tools or tell the user to update DwemerDistro.'];
        }
        try {
            $data = DistroCli::read([$command, ...$rest]);
        } catch (\RuntimeException $exception) {
            return ['summary' => ucfirst($summary) . ' (failed)', 'text' => 'The distro read failed: ' . $exception->getMessage()];
        }

        return ['summary' => ucfirst($summary), 'text' => DistroCli::forModel($data)];
    }

    /**
     * Reads recent log lines of a server or shared log.
     *
     * @param array<mixed> $args
     * @return array{summary: string, text: string}
     */
    private static function logs(array $args): array
    {
        $source = $args['source'] ?? null;
        if (!is_string($source) || !in_array($source, [...DistroCli::PRODUCTS, 'apache', 'postgres'], true)) {
            throw new InvalidArgumentException('source must be a server id, apache or postgres.');
        }
        $lines = $args['lines'] ?? 60;
        if (!is_int($lines) || $lines < 1 || $lines > 200) {
            $lines = 60;
        }
        $rest = [$source, '--lines', (string) $lines];
        $query = $args['query'] ?? null;
        if (is_string($query) && trim($query) !== '') {
            $query = trim(preg_replace('/[^A-Za-z0-9_.:\- ]/', ' ', $query) ?? '');
            if ($query !== '') {
                $rest[] = '--query';
                $rest[] = mb_substr($query, 0, 120);
            }
        }

        return self::distro('logs', $rest, "{$source} log, last {$lines} lines");
    }

    /**
     * Lists change targets from Core's typed operations, or explains why changes are unavailable.
     *
     * @return array{summary: string, text: string}
     */
    private static function targets(): array
    {
        if (CoreOperations::available()) {
            try {
                return ['summary' => 'Changeable targets', 'text' => DistroCli::forModel(CoreOperations::targets())];
            } catch (\RuntimeException $exception) {
                return ['summary' => 'Changeable targets (failed)', 'text' => 'Could not list targets: ' . $exception->getMessage()];
            }
        }

        return [
            'summary' => 'Changeable targets (distro changes unavailable)',
            'text' => 'This DwemerDistro does not offer the typed operations endpoint for CHIM 4 yet (' . (CoreOperations::unavailableReason() ?? 'unknown')
                . '). Only CHIM 4 setting changes can be proposed. For services, tell the user to update DwemerDistro or use the DwemerDistro launcher.',
        ];
    }

    /**
     * Summarizes the support-relevant chevo settings with connector labels, never keys.
     *
     * @return array{summary: string, text: string}
     */
    private static function settings(): array
    {
        $config = new ConfigManager();
        $keys = [
            ConfigManager::LLM_DEFAULT, ConfigManager::LLM_BACKGROUND_LARGE, ConfigManager::LLM_BACKGROUND_SMALL,
            ConfigManager::LLM_DECISIONS, ConfigManager::LLM_DIRECTOR, ConfigManager::NPC_TTS_CONNECTOR_ID,
            ConfigManager::PLAYER_TTS, ConfigManager::PLAYER_TTS_CONNECTOR_ID, ConfigManager::STT_CONNECTOR_ID,
            ConfigManager::OPEN_MIC_ENABLED, ConfigManager::CONVERSATION_MODE,
            ...array_values(ConfigManager::DIALOGUE_CONNECTORS),
        ];
        $values = $config->getMany(...$keys);
        $assistant = AssistantSettings::all();
        $assistantConnector = AssistantSettings::connector();

        return ['summary' => 'CHIM 4 settings', 'text' => DistroCli::forModel([
            'settings' => $values,
            'assistant' => $assistant + ['effective_connector' => $assistantConnector],
            'note' => 'Connector values are connector ids; use chevo_connectors to see their labels.',
        ])];
    }

    /**
     * Lists saved connectors of one kind without credentials.
     *
     * @return array{summary: string, text: string}
     */
    private static function connectors(mixed $kind): array
    {
        $host = static fn (?string $url): string => is_string($url) ? (string) (parse_url($url, PHP_URL_HOST) ?? '') . (parse_url($url, PHP_URL_PORT) ? ':' . parse_url($url, PHP_URL_PORT) : '') : '';
        $rows = match ($kind) {
            'llm' => array_map(static fn (LlmConnector $c): array => [
                'id' => $c->getId(), 'label' => $c->getLabel(), 'driver' => $c->getDriver(), 'model' => $c->getModel(),
                'host' => $host($c->getUrl()), 'key_badge' => $c->getApiBadgeId() !== null,
            ], LlmConnector::listAll()),
            'tts' => array_map(static fn (TtsConnector $c): array => [
                'id' => $c->getId(), 'label' => $c->getLabel(), 'driver' => $c->getDriver(), 'host' => $host($c->getUrl()), 'key_badge' => $c->getApiBadgeId() !== null,
            ], TtsConnector::listAll()),
            'stt' => self::sttConnectors($host),
            default => throw new InvalidArgumentException('kind must be llm, tts or stt.'),
        };

        return ['summary' => strtoupper((string) $kind) . ' connectors', 'text' => DistroCli::forModel(['connectors' => array_slice($rows, 0, 60)])];
    }

    /**
     * Lists the STT connectors by probing small ids (there is no list call for them).
     *
     * @return list<array<string, mixed>>
     */
    private static function sttConnectors(\Closure $host): array
    {
        $rows = [];
        for ($id = 1; $id <= 40; $id++) {
            $connector = SttConnector::findById($id);
            if ($connector !== null) {
                $rows[] = ['id' => $id, 'driver' => $connector->getDriver(), 'host' => $host($connector->getUrl()), 'key_badge' => $connector->getApiBadgeId() !== null];
            }
        }

        return $rows;
    }

    /**
     * Runs one of the CHIM 4 server log tools.
     *
     * @param array<mixed> $args
     * @return array{summary: string, text: string}
     */
    private static function serverLogs(array $args): array
    {
        $tool = $args['tool'] ?? null;
        if (!is_string($tool) || !in_array($tool, self::LOG_TOOLS, true)) {
            throw new InvalidArgumentException('tool must be one of ' . implode(', ', self::LOG_TOOLS) . '.');
        }
        $inner = is_array($args['args'] ?? null) ? $args['args'] : [];
        $result = ServerLogTools::call($tool, $inner);

        return ['summary' => 'Server logs: ' . $result['summary'], 'text' => LogRedactor::redact($result['text'])];
    }

    /**
     * Returns an optional product argument as a list.
     *
     * @param array<mixed> $args
     * @return list<string>
     */
    private static function optionalProduct(array $args): array
    {
        $product = $args['product'] ?? null;
        if ($product === null || $product === '') {
            return [];
        }
        // chevo is not a Core status product (its logs are); it reports through chevo_server instead.
        if (!is_string($product) || $product === 'chevo' || !in_array($product, DistroCli::PRODUCTS, true)) {
            throw new InvalidArgumentException('product must be one of ' . implode(', ', DistroCli::PRODUCTS) . '.');
        }

        return [$product];
    }

    /**
     * Validates a service id shape (Core checks it against its own list).
     */
    private static function serviceId(mixed $service): string
    {
        if (!is_string($service) || preg_match('/^[a-z][a-z0-9-]{1,31}$/', $service) !== 1) {
            throw new InvalidArgumentException('service must be a service id from service_list.');
        }

        return $service;
    }

    /**
     * Returns the CHIM 4 web UI page map.
     */
    private static function pages(): string
    {
        return <<<TEXT
Configuration: LLM Connectors, TTS Connectors, STT Connectors, ITT Connectors, API Keys, Settings (Models: which model each task uses; Dialogue; Memory; Context; World), Prompts Manager, Profiles, Narrators, Player.
Roleplay: NPCs, Narration, Quests, Oghma, Background Life, Events, Memories.
Control Panel: Server Logs, Request Logs, Response Queue, Cost Breakdown, Playthrough Management, Database.
TTS Studio: voices and local TTS services.
Server status and migrations: /chevo/?status
DwemerDistro launcher (Windows): starts, stops and updates the distro and its services; LOGS > Generate Distro Debugging Logs for support.
The assistant panel (bubble at the bottom right of every page) has its own settings: name, model, in-game voice.
TEXT;
    }
}
