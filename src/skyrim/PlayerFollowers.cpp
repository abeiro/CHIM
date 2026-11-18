// The vanilla follower system. See PlayerFollowers.h.

#include "skyrim/PlayerFollowers.h"

#include <optional>

namespace chim {
    namespace {
        // The Skyrim.esm form argLocalId as type T, or nullptr when it is missing or of another type.
        template <class T>
        T* skyrimForm(RE::FormID argLocalId) {
            auto* data = RE::TESDataHandler::GetSingleton();
            return data ? data->LookupForm<T>(argLocalId, "Skyrim.esm") : nullptr;
        }

        // True when argActor is in argFaction with a rank of 0 or more; a dismissed follower keeps
        // CurrentFollowerFaction at rank -1.
        bool inFaction(RE::Actor& argActor, RE::TESFaction* argFaction) {
            return argFaction && argActor.GetFactionRank(argFaction, false) >= 0;
        }

        // The Papyrus handle of argQuest when it carries a bound argScript, or nothing.
        std::optional<RE::VMHandle> scriptHandle(RE::TESQuest* argQuest, const char* argScript) {
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
            if (!argQuest || !policy) {
                return std::nullopt;
            }
            const auto handle = policy->GetHandleForObject(RE::FormType::Quest, argQuest);
            RE::BSTSmartPointer<RE::BSScript::Object> object;
            if (handle == policy->EmptyHandle() || !vm->FindBoundObject(handle, argScript, object) || !object) {
                return std::nullopt;
            }
            return handle;
        }
    }

    PlayerFollowers::Standing PlayerFollowers::standingOf(RE::Actor& argActor) {
        // A player teammate follows through its own package even outside CurrentFollowerFaction, as
        // quest companions do, so it counts as active too.
        if (argActor.IsPlayerTeammate() || inFaction(argActor, skyrimForm<RE::TESFaction>(CURRENT_FOLLOWER_FACTION))) {
            return Standing::ACTIVE;
        }
        if (inFaction(argActor, skyrimForm<RE::TESFaction>(POTENTIAL_FOLLOWER_FACTION))) {
            return Standing::POTENTIAL;
        }
        return Standing::NONE;
    }

    bool PlayerFollowers::canRecruit() {
        // The vanilla recruitment line asks for PlayerFollowerCount below 1; frameworks that allow
        // more followers keep that global low, so the same rule respects them.
        auto* quest = skyrimForm<RE::TESQuest>(DIALOGUE_FOLLOWER_QUEST);
        const auto* count = skyrimForm<RE::TESGlobal>(PLAYER_FOLLOWER_COUNT);
        if (!quest || !count || !quest->IsRunning() || count->value >= 1.0f) {
            return false;
        }
        return scriptHandle(quest, FOLLOWER_SCRIPT).has_value();
    }

    bool PlayerFollowers::recruit(RE::Actor& argActor) {
        // The call runs later on a Papyrus thread; its result is not needed, the follower system
        // reports the new follower through its own faction and alias.
        const auto handle = scriptHandle(skyrimForm<RE::TESQuest>(DIALOGUE_FOLLOWER_QUEST), FOLLOWER_SCRIPT);
        if (!handle) {
            spdlog::warn("follower_recruit_failed npc={:08X} reason=no_follower_script", argActor.GetFormID());
            return false;
        }
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        RE::TESObjectREFR* follower = &argActor;
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        auto* args = RE::MakeFunctionArguments(std::move(follower));
        if (!vm->DispatchMethodCall(*handle, FOLLOWER_SCRIPT, "SetFollower", args, noResult)) {
            spdlog::warn("follower_recruit_failed npc={:08X} reason=dispatch_refused", argActor.GetFormID());
            return false;
        }
        spdlog::info("follower_recruit_requested npc={:08X}", argActor.GetFormID());
        return true;
    }

    bool PlayerFollowers::resumeFollowing(RE::Actor& argActor) {
        // Only a set WaitingForPlayer is cleared; a follower already following is left untouched.
        auto* values = argActor.AsActorValueOwner();
        if (!values || values->GetActorValue(RE::ActorValue::kWaitingForPlayer) == 0.0f) {
            return false;
        }
        values->SetActorValue(RE::ActorValue::kWaitingForPlayer, 0.0f);
        if (argActor.Is3DLoaded() && argActor.GetActorRuntimeData().currentProcess) {
            argActor.EvaluatePackage(true, false);
        }
        spdlog::info("follower_wait_ended npc={:08X}", argActor.GetFormID());
        return true;
    }
}
