// Registration and implementation of the native functions chim.dll offers to Papyrus.

#include "skyrim/Papyrus.h"

#include "features/dialogue/DialogueActions.h"

namespace chim {
    // Hands registerFunctions to SKSE, which calls it once the Papyrus virtual machine exists.
    bool Papyrus::install() {
        const auto* papyrus = SKSE::GetPapyrusInterface();
        if (!papyrus) {
            spdlog::error("papyrus_unavailable reason=no_papyrus_interface");
            return false;
        }
        if (!papyrus->Register(registerFunctions)) {
            spdlog::error("papyrus_unavailable reason=register_failed");
            return false;
        }
        return true;
    }

    // Binds each native function to its name in CHIM_Functions.psc. The last argument (false) makes
    // the virtual machine run the function in step with the game's main thread, so a function may
    // read game objects safely. Pass true only for a function that touches no game state.
    bool Papyrus::registerFunctions(RE::BSScript::IVirtualMachine* argVm) {
        if (!argVm) {
            spdlog::error("papyrus_functions_not_registered reason=no_virtual_machine");
            return false;
        }
        argVm->RegisterFunction("getChimServerVersion", SCRIPT_NAME, getChimServerVersion, false);
        argVm->RegisterFunction("sendActionObservation", SCRIPT_NAME, sendActionObservation, false);
        argVm->RegisterFunction("requestActionDialogue", SCRIPT_NAME, requestActionDialogue, false);
        spdlog::info("papyrus_functions_registered script={}", SCRIPT_NAME);
        return true;
    }

    // The call is queued on the VM, which takes ownership of the arguments; no result is awaited.
    void Papyrus::fakeDialogueWith(RE::Actor* argNpc, RE::Actor* argListener) {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (argListener == argNpc) {
            argListener = RE::PlayerCharacter::GetSingleton();
        }
        if (!vm || !argNpc || !argListener) {
            return;
        }
        constexpr std::int32_t NO_ANIMATION = 0;
        constexpr std::int32_t MOVE_HEAD = 1;
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        // MakeFunctionArguments takes values, not const references, so the constants are copied.
        auto* args = RE::MakeFunctionArguments(std::move(argNpc), std::move(argListener), std::int32_t{NO_ANIMATION}, std::int32_t{MOVE_HEAD});
        if (!vm->DispatchStaticCall(HELPERS_SCRIPT, "FakeDialogueWith", args, noResult)) {
            spdlog::warn("papyrus_call_failed script={} function=FakeDialogueWith", HELPERS_SCRIPT);
        }
    }

    void Papyrus::endDialogue(RE::Actor* argNpc) {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !argNpc) {
            return;
        }
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        auto* args = RE::MakeFunctionArguments(std::move(argNpc));
        if (!vm->DispatchStaticCall(HELPERS_SCRIPT, "EndDialogue", args, noResult)) {
            spdlog::warn("papyrus_call_failed script={} function=EndDialogue", HELPERS_SCRIPT);
        }
    }

    void Papyrus::clearLookAt(RE::Actor* argNpc) {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !argNpc || argNpc->IsPlayerRef()) {
            return;
        }
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        auto* args = RE::MakeFunctionArguments(std::move(argNpc));
        if (!vm->DispatchStaticCall(HELPERS_SCRIPT, "ClearLookAt", args, noResult)) {
            spdlog::warn("papyrus_call_failed script={} function=ClearLookAt", HELPERS_SCRIPT);
        }
    }

    void Papyrus::inspectTarget(RE::Actor* argNpc, RE::Actor* argTarget, const std::string& argActionId) {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !argNpc || !argTarget) {
            return;
        }
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        auto* args = RE::MakeFunctionArguments(std::move(argNpc), std::move(argTarget), RE::BSFixedString(argActionId));
        if (!vm->DispatchStaticCall(HELPERS_SCRIPT, "InspectTarget", args, noResult)) {
            spdlog::warn("papyrus_call_failed script={} function=InspectTarget", HELPERS_SCRIPT);
        }
    }

    // Registered with the game-thread flag, so the target is read where the NPC stands now.
    bool Papyrus::sendActionObservation(RE::StaticFunctionTag*, RE::Actor* argNpc, RE::Actor* argTarget, std::string argActionId) {
        return DialogueActions::get().sendObservation(argNpc, argTarget, argActionId);
    }

    bool Papyrus::requestActionDialogue(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argActionId) {
        return DialogueActions::get().requestDialogue(argNpc, argActionId);
    }

    // Placeholder until the server reports its version, for example in a future handshake;
    // scripts can already call it and check for "unknown".
    std::string Papyrus::getChimServerVersion(RE::StaticFunctionTag*) {
        return UNKNOWN_SERVER_VERSION;
    }
}
