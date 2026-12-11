<?php

/**
 * How an npc.add request asks for the NPC to be activated.
 *
 * "auto" leaves the decision to NpcManagementPolicy. "manual" means the
 * player pressed the activation key on this NPC: the server activates it
 * whenever it is registered, even when the policy would not.
 */
declare(strict_types=1);

namespace Chevo\Managers\NpcRegistration;

enum NpcActivation: string
{
    case Auto = 'auto';
    case Manual = 'manual';
}
