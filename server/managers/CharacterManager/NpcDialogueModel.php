<?php

/**
 * Selects the chat connector for an admitted dialogue request.
 *
 * Chat modes are the user's named list in core_chat_mode. llm.conversation_mode stores one mode's key, or Rotate.
 * Each mode names one Global LLM connector; a mode that names none, or no longer exists, uses Standard's.
 */
declare(strict_types=1);

namespace Chim\Managers\CharacterManager;

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\ConfigSetting;
use Chim\Core\Entities\System\LlmConnector;
use Chim\Drivers\Llm\LLMWrapper;
use Chim\Managers\ConfigManager\ConfigManager;
use Doctrine\DBAL\Exception\TableNotFoundException;

final class NpcDialogueModel
{
    /** Connector a book comment uses when that reading stored no model. Not an NPC dialogue route. */
    public const COMPATIBILITY_CONNECTOR_ID = 1;
    public const STANDARD = 'standard';
    public const ROTATE = 'rotate';

    /** True only when dialogue.connector.global_only is stored as boolean true. */
    public static function globalOnly(): bool
    {
        $stored = ConfigSetting::readValues([ConfigManager::DIALOGUE_GLOBAL_ONLY]);

        return ($stored[ConfigManager::DIALOGUE_GLOBAL_ONLY] ?? null) === true;
    }

    /**
     * Returns every chat mode in list order, keyed by mode key.
     *
     * Before the chat modes migration (no core_chat_mode yet) there is only Standard, with no connector.
     *
     * @return array<string, array{key: string, name: string, connector_id: int|null, icon: string, color: string, in_rotation: bool}>
     */
    public static function modes(): array
    {
        try {
            $rows = Database::getEntityManager()->getConnection()->fetchAllAssociative(
                'SELECT mode_key, name, connector_id, icon, color, in_rotation FROM core_chat_mode ORDER BY position, id'
            );
        } catch (TableNotFoundException) {
            $rows = [['mode_key' => self::STANDARD, 'name' => 'Standard', 'connector_id' => null, 'icon' => 'chat', 'color' => '', 'in_rotation' => true]];
        }
        $modes = [];
        foreach ($rows as $row) {
            $modes[(string) $row['mode_key']] = [
                'key' => (string) $row['mode_key'],
                'name' => (string) $row['name'],
                'connector_id' => $row['connector_id'] === null ? null : (int) $row['connector_id'],
                'icon' => (string) $row['icon'],
                'color' => (string) $row['color'],
                'in_rotation' => (bool) $row['in_rotation'],
            ];
        }

        return $modes;
    }

    /**
     * Lists the modes the game and the chat menu offer: key, name, icon and colour, in list order.
     *
     * @return list<array{key: string, name: string, icon: string, color: string}>
     */
    public static function modeList(): array
    {
        return array_map(
            static fn (array $mode): array => ['key' => $mode['key'], 'name' => $mode['name'], 'icon' => $mode['icon'], 'color' => $mode['color']],
            array_values(self::modes())
        );
    }

    /** Reports the saved conversation mode, including Rotate. A mode that no longer exists reads as Standard. */
    public static function storedMode(): string
    {
        $mode = (new ConfigManager())->explain(ConfigManager::CONVERSATION_MODE)['value'];
        if ($mode === self::ROTATE || (is_string($mode) && isset(self::modes()[$mode]))) {
            return $mode;
        }

        return self::STANDARD;
    }

    /** Routes callers outside ordinary exchanges to Standard when Rotate is selected. */
    public static function activeMode(): string
    {
        $mode = self::storedMode();

        return $mode === self::ROTATE ? self::STANDARD : $mode;
    }

    /** Chooses the concrete mode to hold for this exchange and its Rechat replies. */
    public static function exchangeMode(?int $characterId): string
    {
        $mode = self::storedMode();
        if ($mode !== self::ROTATE) {
            return $mode;
        }
        if ($characterId === null || !(new ConfigManager())->isOn(ConfigManager::DIALOGUE_CONNECTOR_ROTATE, $characterId)) {
            return self::STANDARD;
        }
        $roles = self::eligibleRotationRoles($characterId);

        return $roles === [] ? self::STANDARD : $roles[array_rand($roles)];
    }

    /**
     * Returns the keys of the modes Rotate may pick, in list order: in rotation, with a usable chat connector.
     *
     * Two modes on the same connector count once. Validation looks only at stored connector records, so
     * admission never loads credentials or calls a provider.
     *
     * @return list<string>
     */
    public static function eligibleRotationRoles(int $characterId): array
    {
        $modes = array_filter(self::modes(), static fn (array $mode): bool => $mode['in_rotation'] && $mode['connector_id'] !== null);
        $connectors = LlmConnector::findByIds(array_column($modes, 'connector_id'));
        $roles = [];
        foreach ($modes as $key => $mode) {
            $id = $mode['connector_id'];
            $connector = $connectors[$id] ?? null;
            if ($connector === null) {
                continue;
            }
            unset($connectors[$id]);
            $parts = parse_url(trim((string) $connector->getUrl()));
            if (!is_array($parts)
                || !in_array(strtolower($parts['scheme'] ?? ''), ['http', 'https'], true)
                || empty($parts['host']) || isset($parts['user']) || isset($parts['pass']) || isset($parts['fragment'])
                || LLMWrapper::isDecisionOnly($connector->getModel(), $parts)) {
                continue;
            }
            $roles[] = $key;
        }

        return $roles;
    }

    /** Resolves one mode without loading provider credentials or calling a provider. Every NPC uses the same modes. */
    public static function connectorFor(?int $characterId, string $mode = self::STANDARD): array
    {
        return self::forProfile(null, $mode);
    }

    /**
     * Returns the mode's connector, or Standard's when the mode names none or no longer exists.
     *
     * Chat modes are Global, so the profile does not change the route; profile_id is always null.
     *
     * @return array{connector_id: int|null, source: string, profile_id: null, effective_mode: string}
     */
    public static function forProfile(?int $profileId, string $mode = self::STANDARD): array
    {
        $modes = self::modes();
        foreach ($mode === self::STANDARD ? [self::STANDARD] : [$mode, self::STANDARD] as $key) {
            $connectorId = $modes[$key]['connector_id'] ?? null;
            if ($connectorId !== null) {
                return ['connector_id' => $connectorId, 'source' => ConfigManager::SCOPE_GLOBAL, 'profile_id' => null, 'effective_mode' => $key];
            }
        }

        return ['connector_id' => null, 'source' => NpcVoice::SOURCE_UNSET, 'profile_id' => null, 'effective_mode' => self::STANDARD];
    }
}
