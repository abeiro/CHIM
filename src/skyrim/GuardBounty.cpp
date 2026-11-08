// Reads the player's crime gold for the selected guard's effective crime faction.
#include "skyrim/GuardBounty.h"

#include <Windows.h>

namespace chim {
    std::optional<GuardBountyReading> GuardBounty::read(RE::Actor* selectedListener, RE::FormID listenerId) {
        // Check thread affinity before resolving the handle or examining either actor.
        const auto* main = RE::Main::GetSingleton();
        if (!main || main->threadID != ::GetCurrentThreadId() || !selectedListener || !listenerId) {
            return std::nullopt;
        }

        const auto listener = RE::ActorHandle(selectedListener).get();
        if (!listener || listener.get() != selectedListener || listener->GetFormID() != listenerId || listener->IsPlayerRef() ||
            listener->IsDeleted() || listener->IsDisabled() || listener->IsDead() || !listener->Is3DLoaded() ||
            !listener->GetParentCell() || !listener->IsGuard()) {
            return std::nullopt;
        }

        // GetCrimeGold also returns zero without a player singleton. Establish a live player and
        // a real faction before treating any returned number as a known total.
        GuardBountyReading reading;
        const auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* faction = listener->GetCrimeFaction();
        if (faction && !faction->IsDeleted()) {
            reading.factionId = faction->GetFormID();
        }
        if (!player || player->GetFormID() != 0x14 || !player->GetParentCell() || !reading.factionId) {
            return reading;
        }

        const auto total = faction->GetCrimeGold();
        if (total >= 0) {
            reading.total = total;
        }
        return reading;
    }
}
