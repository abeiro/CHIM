<?php

/**
 * Chooses the vision (ITT) connector of an NPC's profile, the one rule shared by Soulgaze and the editor.
 */
declare(strict_types=1);

namespace Chevo\Managers\CharacterManager;

use Chevo\Core\Entities\System\Profile;
use Chevo\Managers\ConfigManager\ConfigManager;

final class NpcVision
{
    // No connector chosen: vision is off. There is no compatibility connector.
    public const SOURCE_DISABLED = 'disabled';

    /**
     * Returns the vision connector for a profile (null for an NPC without one), and which rule chose it.
     *
     * The profile chooses first. Without one, the default profile's connector
     * is used until the settings migration is applied, then
     * ConfigManager::VISION_CONNECTOR_ID. While NpcDialogueModel::globalOnly()
     * is true, only that Global row is used and a profile column is not an
     * override. When none is chosen vision is disabled (connector_id null).
     * $defaultProfileId replaces default_profile_id on every route except the
     * fresh marker.
     *
     * @return array{connector_id: int|null, source: string, profile_id: int|null}
     */
    public static function connectorFor(?int $profileId, ?int $defaultProfileId = null): array
    {
        if (NpcDialogueModel::globalOnly()) {
            return self::fromGlobal(null);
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
