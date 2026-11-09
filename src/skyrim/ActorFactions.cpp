// Queries effective guild membership without traversing or mutating an actor's faction lists.
#include "skyrim/ActorFactions.h"

#include "skyrim/ActorCondition.h"

namespace chim {
    std::optional<ActorFactionReading> ActorFactions::read(RE::Actor* actor, RE::FormID expectedRef) {
        // Keep the runtime and lifetime checks ahead of any actor data access.
        if (REL::Module::get().version() != REL::Version{1, 6, 1170, 0} ||
            !ActorCondition::onMainThread() || !actor || !expectedRef || actor->GetFormID() != expectedRef ||
            actor->IsPlayerRef() || actor->IsDeleted() || actor->IsDisabled() || actor->IsDead() ||
            !actor->Is3DLoaded() || !actor->GetParentCell() || !actor->GetActorRuntimeData().currentProcess ||
            !actor->GetActorBase()) {
            return std::nullopt;
        }
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return std::nullopt;
        }

        constexpr auto PLUGIN = "Skyrim.esm";
        constexpr RE::FormID GUILDS[] = {0x1F259, 0x29DA9, 0x4135B, 0x48362};
        ActorFactionReading reading;
        // Only query known original FACT records, even when another plugin uses the same display name.
        for (const auto local : GUILDS) {
            auto* faction = data->LookupForm<RE::TESFaction>(local, PLUGIN);
            const auto* origin = faction ? faction->GetFile(0) : nullptr;
            if (!origin || _stricmp(origin->GetFilename().data(), PLUGIN) != 0 ||
                faction->GetLocalFormID() != local) {
                reading.complete = false;
                continue;
            }
            if (!actor->IsInFaction(faction)) {
                continue;
            }
            const auto rank = actor->GetFactionRank(faction, false);
            if (rank < 0 || rank > 127) {
                reading.complete = false;
                continue;
            }
            reading.guilds.push_back({local, rank});
        }
        return reading;
    }
}
