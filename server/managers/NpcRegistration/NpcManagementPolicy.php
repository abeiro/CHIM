<?php

/**
 * Decides who manages a registered NPC and whether it is activated automatically.
 *
 * Every NPC is managed by the plugin and activated automatically for now.
 * This class is the one place where future rules, such as per-NPC user
 * choices or leaving creatures inactive, will be added. The player's
 * activation key (npc.activation "manual") activates an NPC whatever the
 * policy says; NpcRegistrar applies that.
 */
declare(strict_types=1);

namespace Chevo\Managers\NpcRegistration;

use Chevo\Managers\ReferenceResolver\ReferenceResolution;

class NpcManagementPolicy
{
    public const MANAGED_BY_PLUGIN = 'plugin';

    // How an active NPC was activated, sent as npc.activation_reason.
    public const ACTIVATED_BY_POLICY = 'policy';
    public const ACTIVATED_MANUALLY = 'manual';

    /**
     * Returns who manages the NPC; currently always the plugin.
     */
    public function managerFor(ReferenceResolution $actor, NpcRegistrationRequest $request): string
    {
        return self::MANAGED_BY_PLUGIN;
    }

    /**
     * Returns why the NPC is not activated automatically, or null when it is; currently every NPC is.
     *
     * The reason, such as "creature", is sent to the DLL as
     * npc.activation_reason while the NPC stays inactive, so the player can
     * be told why and press the activation key.
     */
    public function inactiveReasonFor(ReferenceResolution $actor, NpcRegistrationRequest $request): ?string
    {
        return null;
    }
}
