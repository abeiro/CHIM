<?php

/**
 * Applies Home's first-run choices through the same connector, key and setting writers as Configuration.
 * Only explicit discovery and test requests contact a service. The browser cannot supply a destination.
 */
declare(strict_types=1);

use Chim\Core\DbManager\Database;
use Chim\Core\DbManager\Editor\EditError;
use Chim\Core\DbManager\Editor\EntityEditor;
use Chim\Core\Entities\System\ApiBadge;
use Chim\Core\Entities\System\ApiKeyAdmin;
use Chim\Core\Entities\System\ApiKeyPolicy;
use Chim\Core\Entities\System\ConfigSetting;
use Chim\Drivers\Llm\Drivers\DecisionModelDriver;
use Chim\Drivers\Llm\LLMWrapper;
use Chim\Lib\SharedKeyStore;
use Chim\Managers\ConfigManager\ConfigManager;
use Doctrine\DBAL\Connection;

final class Quickstart
{
    private const SERVICES = [
        'openrouter' => 'https://openrouter.ai/api/v1',
        'nanogpt' => 'https://api.nano-gpt.com/api/v1',
        'ploofy' => 'https://ploofy.ai/llm/v1',
        'local' => 'http://127.0.0.1:1234/v1',
    ];

    // Keep the tested Standard model and the saved routes together. Local models come from LLM Studio.
    private const PRESETS = [
        'openrouter' => [
            'standard' => 'deepseek/deepseek-v4-flash', 'powerful' => 'z-ai/glm-5.2',
            'small' => 'google/gemini-3.1-flash-lite', 'large' => 'deepseek/deepseek-v4-pro',
            'vision' => 'google/gemini-3.5-flash-lite', 'visionLabel' => 'Gemini 3.5 Flash Lite',
        ],
        'ploofy' => [
            'standard' => 'swift', 'powerful' => 'sage', 'director' => 'powerful',
            'small' => 'swift', 'large' => 'novelist',
        ],
        'nanogpt' => [
            'standard' => 'deepseek/deepseek-v4-flash-0423', 'powerful' => 'z-ai/glm-5.2',
            'small' => 'z-ai/glm-5.3-flash', 'large' => 'deepseek/deepseek-v4-pro-20260423',
            'vision' => 'z-ai/glm-5.3-flash', 'visionLabel' => 'GLM 5.3 Flash',
        ],
    ];

    /** Validate the selected provider before resolving any credential or contacting a service. */
    public static function run(EntityEditor $editor, array $body): array
    {
        $db = Database::getEntityManager()->getConnection();
        $action = $body['action'] ?? '';
        if ($action === 'skip') {
            ConfigSetting::saveValue('internal.quickstart.pending', null, null, false);
            return ['ok' => true];
        }
        $provider = $body['provider'] ?? '';
        if (!is_string($provider) || !isset(self::SERVICES[$provider])) {
            throw EditError::invalid('Choose a provider.');
        }
        $router = $provider === 'openrouter';
        $local = $provider === 'local';
        $url = self::SERVICES[$provider] . '/chat/completions';
        $driver = $router ? 'openrouterjson' : 'openaijson';
        $secret = $body['secret'] ?? '';
        if (!is_string($secret) || ($secret !== '' && ($local || !preg_match('/\A[!-~]{1,4096}\z/', $secret)))) {
            throw EditError::invalid('Check the API key for spaces or line breaks.');
        }
        if ($action === 'speech') {
            $status = [];
            foreach (['tts' => 8086, 'stt' => 8022] as $service => $port) {
                $handle = curl_init("http://127.0.0.1:{$port}/health");
                curl_setopt_array($handle, [CURLOPT_TIMEOUT => 2, CURLOPT_RETURNTRANSFER => true]);
                $reply = json_decode((string) curl_exec($handle), true);
                $status[$service] = curl_getinfo($handle, CURLINFO_HTTP_CODE) === 200
                    && in_array($reply['status'] ?? null, ['ok', 'healthy'], true);
            }
            return $status;
        }
        // Match the same provider and origin as normal dispatch. Setup only reads metadata, never the global secret.
        $badge = null;
        $source = $local ? 'local' : 'missing';
        if (!$local && ApiBadge::sharedKeys()->state() === SharedKeyStore::AVAILABLE) {
            $source = ApiBadge::validating(static function () use ($driver, $url): string {
                $catalog = ApiBadge::catalog();
                if (ApiBadge::connectorKey(null, 'llm', ['driver' => $driver, 'url' => $url]) !== null) {
                    return 'distro';
                }
                foreach ($catalog as $entry) {
                    if (ApiKeyPolicy::origin($entry['origin']) === ApiKeyPolicy::origin($url)
                        && ApiKeyPolicy::allows('llm', $driver, $entry['provider'])) {
                        throw EditError::conflict('Choose a single active key for this provider in DwemerDistro.');
                    }
                }
                return 'missing';
            });
        }
        // Shared keys were checked above. A stale link must never count as a usable local key.
        $label = 'Quickstart ' . $provider;
        if ($source === 'missing') {
            $badges = $db->fetchAllKeyValue(
                "SELECT DISTINCT b.id, b.label FROM core_api_badge b JOIN core_llm_connector c ON c.api_badge_id = b.id
                 WHERE c.url = ? AND c.driver = ? AND b.shared_key_id IS NULL AND btrim(b.api_key) <> ''",
                [$url, $driver]
            );
            $owned = array_search($label, $badges, true);
            if ($owned === false) {
                $replacements = preg_grep('/^' . preg_quote($label, '/') . ' [0-9]+$/D', $badges);
                $owned = count($replacements) === 1 ? array_key_first($replacements) : false;
            }
            if ($owned !== false || count($badges) === 1) {
                $badge = (int) ($owned !== false ? $owned : array_key_first($badges));
                $source = 'saved';
            }
        }
        if ($action === 'status') {
            return ['source' => $source];
        }
        if (($body['source'] ?? $source) !== $source || ($source !== 'missing' && $secret !== '')) {
            throw EditError::conflict('The available key changed. Reload Quickstart before continuing.');
        }
        if ($source === 'missing' && $secret === '') {
            throw EditError::invalid('Add a key in DwemerDistro or enter one here.');
        }
        // Resolve only for an explicit provider call. Global connectors keep an empty badge reference.
        $resolve = static fn () => ApiBadge::connectorKey($badge, 'llm', ['driver' => $driver, 'url' => $url]);
        // A supplied model retains the existing single-model setup for custom and local choices.
        $preset = $router || ($body['model'] ?? '') === '' ? (self::PRESETS[$provider] ?? []) : [];
        $model = $preset['standard'] ?? $body['model'] ?? '';
        if ($action === 'models') {
            $reply = self::request(self::SERVICES[$provider] . '/models', $local ? '' : ($secret !== '' ? $secret : (string) $resolve()));
            $models = [];
            foreach ($reply['data'] ?? [] as $row) {
                if (is_string($row['id'] ?? null) && preg_match('/\A[^\x00-\x20\x7f]{1,200}\z/', $row['id'])) {
                    $models[] = $row['id'];
                }
            }
            return ['models' => array_slice(array_unique($models), 0, 1500)];
        }
        if (!is_string($model) || !preg_match('/\A[^\x00-\x20\x7f]{1,200}\z/', $model)) {
            throw EditError::invalid('Enter a model ID without spaces.');
        }
        if (LLMWrapper::isDecisionOnly($model, parse_url($url))) {
            throw EditError::invalid('Choose a chat model. Decision models cannot generate dialogue.');
        }
        if ($action === 'test') {
            $reply = self::request($url, $local ? '' : ($secret !== '' ? $secret : (string) $resolve()), [
                'model' => $model, 'max_tokens' => 120, 'stream' => false,
                'messages' => [['role' => 'user', 'content' => 'Greet a traveler. Return only a JSON object with one short string field called "message".']],
            ]);
            // Match the dialogue parser's tolerance for replies enclosed in a Markdown code block.
            $content = trim((string) ($reply['choices'][0]['message']['content'] ?? ''));
            if (preg_match('/\A```(?:json)?\s*(.*?)\s*```\z/is', $content, $matches)) {
                $content = $matches[1];
            }
            $answer = json_decode($content, true);
            if (!is_string($answer['message'] ?? null) || trim($answer['message']) === '') {
                throw EditError::invalid('The model answered without the requested JSON dialogue. Try another model.');
            }
            return ['ok' => true];
        }
        if ($action !== 'apply') {
            throw EditError::invalid('Unknown setup step.');
        }
        // Serialize repeated submissions. A missing voice or invalid connector must roll back the entire setup.
        return $db->transactional(static function (Connection $db) use ($editor, $body, $provider, $label, $router, $secret, $badge, $driver, $url, $model, $preset): array {
            $modes = $db->fetchAllKeyValue("SELECT mode_key, id FROM core_chat_mode WHERE mode_key IN ('standard','powerful') ORDER BY id FOR UPDATE");
            if (!isset($modes['standard'])) {
                throw EditError::conflict('Standard chat mode is missing.');
            }
            if ($secret !== '') {
                // Cleared or linked badges may still belong to other connectors. Leave them untouched.
                $taken = array_fill_keys($db->fetchFirstColumn(
                    'SELECT label FROM core_api_badge WHERE label = ? OR label LIKE ?',
                    [$label, $label . ' %']
                ), true);
                $name = $label;
                for ($suffix = 2; isset($taken[$name]); ++$suffix) {
                    $name = $label . ' ' . $suffix;
                }
                $badge = ApiKeyAdmin::create(['label' => $name, 'secret' => $secret])['badge']['id'];
            }
            $settings = new ConfigManager();
            $turbo = $router ? null : (int) ($provider === 'nanogpt' && ($body['turbo'] ?? false) === true);
            $standard = self::connector($db, $editor, $url, $driver, $model, $badge, $turbo);
            $editor->update('chat-mode', [(string) $modes['standard']], ['connector_id' => $standard]);
            $powerful = isset($preset['powerful'])
                ? self::connector($db, $editor, $url, $driver, $preset['powerful'], $badge, $turbo)
                : $standard;
            if (isset($modes['powerful'])) {
                $editor->update('chat-mode', [(string) $modes['powerful']], ['connector_id' => $powerful]);
            }
            $settings->set(ConfigManager::CONVERSATION_MODE, 'standard');
            $settings->set(ConfigManager::LLM_DIRECTOR, ($preset['director'] ?? 'standard') === 'powerful' ? $powerful : $standard);
            $settings->set(ConfigManager::LLM_DEFAULT, $standard);
            $routes = [];
            foreach ([ConfigManager::LLM_BACKGROUND_SMALL => 'small', ConfigManager::LLM_BACKGROUND_LARGE => 'large'] as $setting => $role) {
                $task = $preset[$role] ?? $model;
                $routes[$role] = $task === $model ? $standard : self::connector($db, $editor, $url, $driver, $task, $badge, $router ? null : 0);
                $settings->set($setting, $routes[$role]);
            }
            // The small model backs up a failed NPC reply. A provider whose small model is Standard has no backup.
            if ($routes['small'] === $standard) {
                $settings->set(ConfigManager::DIALOGUE_FALLBACK_CONNECTOR_ID, null, null, false);
            } else {
                $settings->set(ConfigManager::DIALOGUE_FALLBACK_CONNECTOR_ID, $routes['small']);
            }
            // OpenRouter and NanoGPT presets get the decision model on the chat key. Custom, Ploofy and local leave it off.
            $decisionsUrl = match (true) {
                $router => DecisionModelDriver::DEFAULT_ENDPOINT,
                $provider === 'nanogpt' && $preset !== [] => DecisionModelDriver::NANOGPT_ENDPOINT,
                default => null,
            };
            if ($decisionsUrl !== null) {
                $decisions = self::connector($db, $editor, $decisionsUrl, $driver, DecisionModelDriver::MODEL, $badge);
                $settings->set(ConfigManager::LLM_DECISIONS, $decisions);
            } else {
                $settings->set(ConfigManager::LLM_DECISIONS, null, null, false);
            }
            if (isset($preset['vision'])) {
                $visionDriver = $router ? 'openrouter' : 'openai';
                // Core binds custom OpenAI-compatible global keys to the local vision driver.
                if (!$router && $badge === null && ApiBadge::validating(static fn () =>
                    ApiBadge::connectorKey(null, 'itt', ['driver' => 'local', 'url' => $url]) !== null
                )) {
                    $visionDriver = 'local';
                }
                $vision = $db->fetchOne("SELECT id FROM core_itt_connector WHERE driver = ? AND url = ?
                    AND metadata->>'model' = ? AND api_badge_id IS NOT DISTINCT FROM ? ORDER BY id LIMIT 1",
                    [$visionDriver, $url, $preset['vision'], $badge]);
                $settings->set(ConfigManager::VISION_CONNECTOR_ID, (int) ($vision ?: $editor->create('itt-connector', [
                    'label' => $preset['visionLabel'], 'driver' => $visionDriver, 'url' => $url,
                    'metadata' => ['model' => $preset['vision']], 'api_badge_id' => $badge,
                ])['id']));
            } else {
                $settings->set(ConfigManager::VISION_CONNECTOR_ID, null, null, false);
            }
            $settings->set(ConfigManager::DECISIONS_ENABLED, $decisionsUrl !== null);
            if (($body['speech'] ?? false) === true) {
                $tts = $db->fetchOne("SELECT id FROM core_tts_connector WHERE driver = 'pockettts' AND url = 'http://127.0.0.1:8086'
                    AND metadata->>'model' = 'pocket-tts' AND metadata->>'api_format' = 'audio_cpp' ORDER BY id LIMIT 1");
                $stt = $db->fetchOne("SELECT id FROM core_stt_connector WHERE driver = 'openai' AND url = 'http://127.0.0.1:8022/v1/audio/transcriptions'
                    AND metadata->>'model' = 'parakeet-tdt-0.6b-v3' ORDER BY id LIMIT 1");
                if (!$tts || !$stt) {
                    throw EditError::conflict('Restore PocketTTS and Parakeet in Settings or keep your current speech settings.');
                }
                $settings->set(ConfigManager::NPC_TTS_CONNECTOR_ID, (int) $tts);
                $settings->set(ConfigManager::STT_CONNECTOR_ID, (int) $stt);
            }
            ConfigSetting::saveValue('internal.quickstart.pending', null, null, false);
            return ['ok' => true, 'model' => $model, 'decisions' => $decisionsUrl !== null];
        });
    }

    /** Keep custom connectors intact. Reuse matching connections and copy the shipped sampling choices for new keys. */
    private static function connector(Connection $db, EntityEditor $editor, string $url, string $driver, string $model, ?int $badge, ?int $turbo = null): int
    {
        $row = $db->fetchAssociative('SELECT * FROM core_llm_connector WHERE url = ? AND driver = ? AND model = ?
            AND (CAST(? AS integer) IS NULL OR turbo = ?) ORDER BY (api_badge_id IS NOT DISTINCT FROM ?) DESC, id LIMIT 1', [$url, $driver, $model, $turbo, $turbo, $badge]);
        if ($row && $row['api_badge_id'] === $badge) {
            return (int) $row['id'];
        }
        $values = ['label' => $model, 'driver' => $driver, 'url' => $url, 'model' => $model, 'api_badge_id' => $badge,
            'max_tokens' => 500, 'enforce_json' => 0, 'json_schema' => 0, 'prefill_json' => 0, 'reasoning_model' => 0,
            'turbo' => $turbo ?? 0, 'metadata' => ['disable_streaming' => false]];
        if ($driver === 'openrouterjson') {
            if (!$row) {
                throw EditError::conflict('A default OpenRouter connector is missing. Check LLM Connectors.');
            }
            foreach (['provider', 'service', 'reasoning_model', 'max_tokens', 'enforce_json', 'json_schema', 'turbo', 'temperature'] as $field) {
                $values[$field] = $row[$field];
            }
            $values['metadata'] = json_decode($row['metadata'] ?? '{}', true);
        }
        return (int) $editor->create('llm-connector', $values)['id'];
    }

    /** Bound model discovery and the optional sample request. Never follow redirects or return raw errors. */
    private static function request(string $url, string $secret, ?array $payload = null): array
    {
        $handle = curl_init($url);
        $data = '';
        $headers = ['Content-Type: application/json'];
        if ($secret !== '') {
            $headers[] = 'Authorization: Bearer ' . $secret;
        }
        curl_setopt_array($handle, [
            CURLOPT_CONNECTTIMEOUT => 4, CURLOPT_TIMEOUT => 25, CURLOPT_HTTPHEADER => $headers,
            CURLOPT_FOLLOWLOCATION => false, CURLOPT_WRITEFUNCTION => static function ($handle, string $bytes) use (&$data): int {
                if (strlen($data) + strlen($bytes) > 4194304) {
                    return 0;
                }
                $data .= $bytes;
                return strlen($bytes);
            },
        ]);
        if ($payload !== null) {
            curl_setopt($handle, CURLOPT_POSTFIELDS, json_encode($payload, JSON_THROW_ON_ERROR));
        }
        if (!curl_exec($handle) || curl_getinfo($handle, CURLINFO_HTTP_CODE) !== 200 || !is_array($reply = json_decode($data, true))) {
            throw EditError::invalid('No usable response. Check the service, key and model ID.');
        }
        return $reply;
    }
}
