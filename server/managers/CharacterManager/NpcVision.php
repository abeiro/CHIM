<?php

/**
 * Chooses the vision (ITT) connector of an NPC's profile, the one rule shared by Soulgaze and the editor, and
 * describes an NPC's appearance from a picture of them.
 */
declare(strict_types=1);

namespace Chim\Managers\CharacterManager;

use Chim\Managers\PromptManager\PromptWording;
use Chim\Core\Entities\System\IttConnector;
use Chim\Core\Entities\System\Profile;
use Chim\Core\Entities\System\VisionDescription;
use Chim\Drivers\Itt\SceneDescription;
use Chim\Managers\ConfigManager\ConfigManager;

final class NpcVision
{
    // No connector chosen: vision is off. There is no compatibility connector.
    public const SOURCE_DISABLED = 'disabled';

    /**
     * Returns the vision connector for a profile (null for an NPC without one), and which rule chose it.
     *
     * The profile chooses first. Without one, the legacy fallback profile's connector
     * is used until the settings migration is applied, then
     * ConfigManager::VISION_CONNECTOR_ID. While NpcDialogueModel::globalOnly()
     * is true, the legacy fallback profile is skipped: the profile, then that
     * Global row. When none is chosen vision is disabled (connector_id null).
     * $defaultProfileId replaces the recorded legacy fallback profile on every
     * route except the fresh marker.
     *
     * @return array{connector_id: int|null, source: string, profile_id: int|null}
     */
    public static function connectorFor(?int $profileId, ?int $defaultProfileId = null): array
    {
        if (NpcDialogueModel::globalOnly()) {
            return self::fromGlobal($profileId);
        }
        $own = $profileId === null ? null : Profile::findById($profileId)?->getIttConnectorId();
        if ($own !== null) {
            return ['connector_id' => $own, 'source' => NpcVoice::SOURCE_NPC_PROFILE, 'profile_id' => $profileId];
        }
        $defaultProfileId = ConfigManager::settingsFallbackProfileId(configured: $defaultProfileId);
        $inherited = $defaultProfileId === null
            ? null
            : Profile::findById($defaultProfileId)?->getIttConnectorId();
        if ($defaultProfileId === null) {
            return self::fromGlobal($profileId === null ? null : $profileId);
        }
        if ($inherited === null) {
            return ['connector_id' => null, 'source' => self::SOURCE_DISABLED, 'profile_id' => null];
        }

        return ['connector_id' => $inherited, 'source' => NpcVoice::SOURCE_DEFAULT_PROFILE, 'profile_id' => $defaultProfileId];
    }

    /**
     * Describes the physical appearance of $name from a picture of them, for the NPC's appearance field.
     *
     * Used by the gallery's "AI appearance" and by the appearance a created NPC gets from its first portrait. The
     * provider's exceptions (InvalidArgumentException for an incomplete connector, VisionProviderException) reach
     * the caller, which decides what to tell the player.
     */
    public static function describeAppearance(IttConnector $connector, string $name, string $jpeg): string
    {
        $instruction = 'Describe the physical appearance of the character in this picture, ' . $name . '. '
            . PromptWording::owned('vision_npc_appearance') . ' Ignore the background behind them (a portrait may use a star field), '
            . 'any game interface, text or subtitles, and do not name anyone else. '
            . 'Start with: ' . $name . ' is';

        return mb_substr(trim(SceneDescription::describe($connector, $jpeg, $instruction)), 0, VisionDescription::MAX_TEXT_LENGTH);
    }

    /**
     * Reads the profile column, then the Global vision setting the editor stores.
     *
     * @return array{connector_id: int|null, source: string, profile_id: int|null}
     */
    private static function fromGlobal(?int $profileId): array
    {
        if ($profileId !== null) {
            $own = Profile::findById($profileId)?->getIttConnectorId();
            if ($own !== null) {
                return ['connector_id' => $own, 'source' => NpcVoice::SOURCE_NPC_PROFILE, 'profile_id' => $profileId];
            }
        }
        $connectorId = ConfigManager::globalConnectorId(ConfigManager::VISION_CONNECTOR_ID);
        if ($connectorId === null) {
            return ['connector_id' => null, 'source' => self::SOURCE_DISABLED, 'profile_id' => null];
        }

        return ['connector_id' => $connectorId, 'source' => ConfigManager::SCOPE_GLOBAL, 'profile_id' => null];
    }
}
