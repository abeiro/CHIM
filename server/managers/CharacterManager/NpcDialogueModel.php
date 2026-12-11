<?php

/** Selects a profile conversation connector for an admitted dialogue request. */
declare(strict_types=1);

namespace Chevo\Managers\CharacterManager;

use Chevo\Core\Entities\System\ConfigSetting;
use Chevo\Core\Entities\System\LlmConnector;
use Chevo\Core\Entities\System\Npc;
use Chevo\Core\Entities\System\Profile;
use Chevo\Drivers\Llm\LLMWrapper;
use Chevo\Managers\ConfigManager\ConfigManager;

final class NpcDialogueModel
{
    /** Connector a book comment uses when that reading stored no model. Not an NPC dialogue route. */
    public const COMPATIBILITY_CONNECTOR_ID = 1;
    public const STANDARD = 'standard';
    public const ROTATE = 'rotate';
    public const SLOTS = [
        self::STANDARD => 'llm_primary_id',
        'fast' => 'llm_secondary_id',
        'powerful' => 'llm_tertiary_id',
        'experimental' => 'llm_quaternary_id',
    ];

    /** True only when dialogue.connector.global_only is stored as boolean true. */
    public static function globalOnly(): bool
    {
        $stored = ConfigSetting::readValues([ConfigManager::DIALOGUE_GLOBAL_ONLY]);

        return ($stored[ConfigManager::DIALOGUE_GLOBAL_ONLY] ?? null) === true;
    }

    /** Reports the saved conversation mode, including Rotate. */
    public static function storedMode(): string
    {
        $mode = (new ConfigManager())->explain(ConfigManager::CONVERSATION_MODE)['value'];
        if (!is_string($mode) || !in_array($mode, ConfigManager::CONVERSATION_MODES, true)) {
            throw new \UnexpectedValueException('The saved conversation mode is invalid.');
        }

        return $mode;
    }

    /** Routes callers outside ordinary exchanges to Standard when Rotate is selected. */
    public static function activeMode(): string
    {
        $mode = self::storedMode();

        return $mode === self::ROTATE ? self::STANDARD : $mode;
    }

    /** Chooses the concrete role to hold for this exchange and its Rechat replies. */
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
     * Returns one role per configured chat connector, in slot order.
     *
     * A missing slot adds no candidate. Validation looks only at stored
     * connector records, so admission never loads credentials or calls a provider.
     *
     * @return list<string>
     */
    public static function eligibleRotationRoles(int $characterId): array
    {
        $profileId = Npc::findByCharacterId($characterId)?->getProfileId();
        $routes = iterator_to_array(self::configuredRoutes($profileId, array_keys(self::SLOTS)));
        $connectors = LlmConnector::findByIds(array_column($routes, 'connector_id'));
        $roles = [];
        foreach ($routes as $slot => $route) {
            $id = $route['connector_id'];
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
            $roles[] = $slot;
        }

        return $roles;
    }

    /** Resolves one mode without loading provider credentials or calling a provider. */
    public static function connectorFor(?int $characterId, string $mode = self::STANDARD): array
    {
        $profileId = $characterId === null ? null : Npc::findByCharacterId($characterId)?->getProfileId();

        return self::forProfile($profileId, $mode);
    }

    /**
     * Inherits a matching profile slot before falling back to Standard.
     *
     * An empty route chooses nothing. An explicitly configured connector,
     * including connector 1, is kept.
     */
    public static function forProfile(?int $profileId, string $mode = self::STANDARD): array
    {
        $modes = $mode === self::STANDARD ? [self::STANDARD] : [$mode, self::STANDARD];
        foreach (self::configuredRoutes($profileId, $modes) as $route) {
            return $route;
        }

        return ['connector_id' => null, 'source' => NpcVoice::SOURCE_UNSET, 'profile_id' => null, 'effective_mode' => self::STANDARD];
    }

    /**
     * Resolves each requested slot in order, without substituting another role.
     *
     * The fresh marker uses Global connectors for all NPCs. On existing
     * installs an edited Global slot takes ownership of that slot. The other
     * slots use the assigned profile and then the default profile, or Global
     * when there is no default profile.
     *
     * @param list<string> $modes
     * @return \Generator<string, array{connector_id: int, source: string, profile_id: int|null, effective_mode: string}>
     */
    private static function configuredRoutes(?int $profileId, array $modes): \Generator
    {
        if (self::globalOnly()) {
            foreach ($modes as $slot) {
                $connectorId = ConfigManager::globalConnectorId(ConfigManager::DIALOGUE_CONNECTORS[$slot]);
                if ($connectorId !== null) {
                    yield $slot => ['connector_id' => $connectorId, 'source' => ConfigManager::SCOPE_GLOBAL,
                        'profile_id' => null, 'effective_mode' => $slot];
                }
            }
            return;
        }
        $defaultId = ConfigManager::settingsFallbackProfileId();
        $profile = $profileId === null || $profileId === $defaultId ? null : Profile::findById($profileId);
        $default = null;
        $checkedDefault = false;
        $owned = ConfigSetting::readValues(array_map(
            static fn (string $slot): string => ConfigManager::DIALOGUE_GLOBAL_SELECTION_PREFIX . $slot,
            $modes
        ));
        foreach ($modes as $slot) {
            if (($owned[ConfigManager::DIALOGUE_GLOBAL_SELECTION_PREFIX . $slot] ?? null) === true) {
                $connectorId = ConfigManager::globalConnectorId(ConfigManager::DIALOGUE_CONNECTORS[$slot]);
                if ($connectorId !== null) {
                    yield $slot => ['connector_id' => $connectorId, 'source' => ConfigManager::SCOPE_GLOBAL,
                        'profile_id' => null, 'effective_mode' => $slot];
                }
                continue;
            }
            $connectorId = $profile?->dialogueConnectorId($slot);
            if ($connectorId !== null) {
                yield $slot => ['connector_id' => $connectorId, 'source' => NpcVoice::SOURCE_NPC_PROFILE,
                    'profile_id' => $profileId, 'effective_mode' => $slot];
                continue;
            }
            if ($defaultId === null) {
                $connectorId = ConfigManager::globalConnectorId(ConfigManager::DIALOGUE_CONNECTORS[$slot]);
                if ($connectorId !== null) {
                    yield $slot => ['connector_id' => $connectorId, 'source' => ConfigManager::SCOPE_GLOBAL,
                        'profile_id' => null, 'effective_mode' => $slot];
                }
                continue;
            }
            if (!$checkedDefault) {
                $default = Profile::findById($defaultId);
                $checkedDefault = true;
            }
            $connectorId = $default?->dialogueConnectorId($slot);
            if ($connectorId !== null) {
                yield $slot => ['connector_id' => $connectorId, 'source' => NpcVoice::SOURCE_DEFAULT_PROFILE,
                    'profile_id' => $defaultId, 'effective_mode' => $slot];
            }
        }
    }
}
