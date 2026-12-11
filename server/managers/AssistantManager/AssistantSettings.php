<?php

/**
 * Reads and writes the distro assistant settings and publishes the small public part for /api/v1/health.
 *
 * The settings live in ConfigManager (assistant.*, not published to the generic settings pages). The
 * health route must not open the database, so every save also writes cache/assistant-public.json with
 * only {enabled, in_game, name}; a missing or unreadable file means the defaults.
 */
declare(strict_types=1);

namespace Chim\Managers\AssistantManager;

use Chim\Core\Entities\System\LlmConnector;
use Chim\Core\Entities\System\TtsConnector;
use Chim\Lib\SoftFailure;
use Chim\Managers\ConfigManager\ConfigManager;
use InvalidArgumentException;
use Throwable;

final class AssistantSettings
{
    public const DEFAULT_NAME = 'Distro Assistant';
    private const PUBLIC_FILE = __DIR__ . '/../../cache/assistant-public.json';
    private const KEYS = [
        'enabled' => ConfigManager::ASSISTANT_ENABLED,
        'in_game' => ConfigManager::ASSISTANT_IN_GAME,
        'name' => ConfigManager::ASSISTANT_NAME,
        'connector_id' => ConfigManager::ASSISTANT_CONNECTOR_ID,
        'tts_connector_id' => ConfigManager::ASSISTANT_TTS_CONNECTOR_ID,
        'voice' => ConfigManager::ASSISTANT_VOICE,
        'brain' => ConfigManager::ASSISTANT_BRAIN,
    ];

    /**
     * Returns every assistant setting with its effective value.
     *
     * @return array{enabled: bool, in_game: bool, name: string, connector_id: ?int, tts_connector_id: ?int, voice: string, brain: string}
     */
    public static function all(): array
    {
        $config = new ConfigManager();
        $values = $config->getMany(...array_values(self::KEYS));
        $name = $values[ConfigManager::ASSISTANT_NAME] ?? self::DEFAULT_NAME;

        return [
            'enabled' => ($values[ConfigManager::ASSISTANT_ENABLED] ?? true) !== false,
            'in_game' => ($values[ConfigManager::ASSISTANT_IN_GAME] ?? true) !== false,
            'name' => is_string($name) && trim($name) !== '' ? $name : self::DEFAULT_NAME,
            'connector_id' => is_int($values[ConfigManager::ASSISTANT_CONNECTOR_ID] ?? null) ? $values[ConfigManager::ASSISTANT_CONNECTOR_ID] : null,
            'tts_connector_id' => is_int($values[ConfigManager::ASSISTANT_TTS_CONNECTOR_ID] ?? null) ? $values[ConfigManager::ASSISTANT_TTS_CONNECTOR_ID] : null,
            'voice' => is_string($values[ConfigManager::ASSISTANT_VOICE] ?? null) ? $values[ConfigManager::ASSISTANT_VOICE] : '',
            'brain' => ($values[ConfigManager::ASSISTANT_BRAIN] ?? 'distro') === 'local' ? 'local' : 'distro',
        ];
    }

    /**
     * Saves the fields present in $changes (validated by ConfigManager) and refreshes the public file.
     *
     * A null connector or empty voice removes the stored value so the fallback applies.
     *
     * @param array<string, mixed> $changes
     * @return array<string, mixed> The settings after the save.
     */
    public static function save(array $changes): array
    {
        $config = new ConfigManager();
        foreach ($changes as $field => $value) {
            if (!isset(self::KEYS[$field])) {
                throw new InvalidArgumentException('Unknown assistant setting.');
            }
            $key = self::KEYS[$field];
            $remove = $value === null || ($field === 'voice' && $value === '');
            if (in_array($field, ['connector_id', 'tts_connector_id'], true) && !$remove) {
                $exists = $field === 'connector_id' ? LlmConnector::findById((int) $value) : TtsConnector::findById((int) $value);
                if (!is_int($value) || $exists === null) {
                    throw new InvalidArgumentException('Choose an existing connector.');
                }
            }
            $config->set($key, $remove ? null : $value, null, !$remove);
        }
        $settings = self::all();
        self::publish($settings);

        return $settings;
    }

    /**
     * Returns the chat connector the assistant uses, or null when none is usable.
     *
     * @return array{id: int, label: string, model: string}|null
     */
    public static function connector(): ?array
    {
        $id = ConfigManager::resolveTaskConnector(
            ConfigManager::ASSISTANT_CONNECTOR_ID,
            ConfigManager::LLM_BACKGROUND_LARGE,
            [ConfigManager::LLM_DEFAULT]
        )['connector_id'];
        $id = ConfigManager::usableChatFallbackConnectorId($id);
        $connector = $id === null ? null : LlmConnector::findById($id);
        if ($connector === null) {
            return null;
        }

        return ['id' => $id, 'label' => (string) ($connector->getLabel() ?? ('Connector #' . $id)), 'model' => (string) ($connector->getModel() ?? '')];
    }

    /**
     * Returns the TTS connector id for in-game speech, or null.
     */
    public static function ttsConnectorId(): ?int
    {
        $settings = self::all();

        return $settings['tts_connector_id'] ?? ConfigManager::globalConnectorId(ConfigManager::NPC_TTS_CONNECTOR_ID);
    }

    /**
     * Returns the public part for /api/v1/health without opening the database.
     *
     * @return array{enabled: bool, in_game: bool, name: string}
     */
    public static function publicPart(): array
    {
        $default = ['enabled' => true, 'in_game' => true, 'name' => self::DEFAULT_NAME];
        $raw = is_file(self::PUBLIC_FILE) && !is_link(self::PUBLIC_FILE) ? @file_get_contents(self::PUBLIC_FILE, false, null, 0, 4096) : false;
        $decoded = is_string($raw) ? json_decode($raw, true) : null;
        if (!is_array($decoded)) {
            return $default;
        }
        $name = $decoded['name'] ?? null;

        return [
            'enabled' => ($decoded['enabled'] ?? true) !== false,
            'in_game' => ($decoded['in_game'] ?? true) !== false,
            'name' => is_string($name) && $name !== '' && mb_strlen($name, 'UTF-8') <= ConfigManager::ASSISTANT_NAME_MAX ? $name : self::DEFAULT_NAME,
        ];
    }

    /**
     * Writes the public part atomically. A failure is logged and leaves the old file.
     *
     * @param array<string, mixed> $settings
     */
    public static function publish(array $settings): void
    {
        try {
            $data = json_encode(
                ['enabled' => $settings['enabled'], 'in_game' => $settings['in_game'], 'name' => $settings['name']],
                JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE
            );
            $temporary = self::PUBLIC_FILE . '.' . bin2hex(random_bytes(4)) . '.tmp';
            if (@file_put_contents($temporary, $data) === false || !@rename($temporary, self::PUBLIC_FILE)) {
                @unlink($temporary);
                throw new \RuntimeException('The public assistant settings could not be written.');
            }
        } catch (Throwable $exception) {
            SoftFailure::log('AssistantSettings', 'publish public settings', $exception);
        }
    }
}
