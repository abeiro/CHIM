// Registration and implementation of the native functions chim.dll offers to Papyrus.

#include "skyrim/Papyrus.h"

#include "core/BuildInfo.h"
#include "core/Config.h"
#include "features/connection/ServerHandshake.h"
#include "features/dialogue/ComeCloser.h"
#include "features/dialogue/DialogueActions.h"
#include "features/dialogue/Toast.h"
#include "features/speech/BFA_API.h"
#include "net/ServerSocket.h"
#include "skyrim/ActorApproach.h"

#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <format>
#include <string_view>

namespace {
    // One chim.ini setting the MCM may read: its "Section.Key" name and how to read it from Config.
    // The tables below are the whole allowlist; nothing else in Config is reachable from Papyrus.
    template <class T>
    struct ReadableSetting {
        std::string_view name;
        T (*read)(const chim::Config&);
    };

    constexpr ReadableSetting<float> NUMBER_SETTINGS[] = {
        {"Chat.ToggleKey", [](const chim::Config& argConfig) { return argConfig.chatToggleKey; }},
        {"Utilities.ToggleKey", [](const chim::Config& argConfig) { return argConfig.utilitiesToggleKey; }},
        {"Voice.PushToTalkKey", [](const chim::Config& argConfig) { return argConfig.voice.pushToTalkKey; }},
        {"Soulgaze.Key", [](const chim::Config& argConfig) { return argConfig.soulgazeKey; }},
        {"Npcs.ActivateKey", [](const chim::Config& argConfig) { return argConfig.npcActivateKey; }},
        {"Npcs.ResetKey", [](const chim::Config& argConfig) { return argConfig.npcResetKey; }},
        {"Audio.Volume", [](const chim::Config& argConfig) { return argConfig.audio.volume; }},
        {"Audio.HeadVoiceVolume", [](const chim::Config& argConfig) { return argConfig.audio.headVoiceVolume; }},
        {"Voice.MaxSeconds", [](const chim::Config& argConfig) { return argConfig.voice.maxSeconds; }},
        {"LipSync.Intensity", [](const chim::Config& argConfig) { return argConfig.lipSync.intensity; }},
        // DialogueResults uses the whole number of turns (1.7 is 1, 0.5 is 0 and so unlimited), so the
        // MCM is given that number rather than the fraction chim.ini may hold.
        {"Dialogue.RechatMaxTurns", [](const chim::Config& argConfig) { return static_cast<float>(static_cast<unsigned>(argConfig.rechatMaxTurns)); }},
        {"Npcs.AddDistance", [](const chim::Config& argConfig) { return argConfig.npcAddDistance; }},
        {"Context.ListenDistance", [](const chim::Config& argConfig) { return argConfig.listenDistance; }},
        {"Context.NearbyDistance", [](const chim::Config& argConfig) { return argConfig.nearbyDistance; }},
        {"Seat.SearchRadius", [](const chim::Config& argConfig) { return argConfig.seat.searchRadius; }},
        {"Seat.DurationGameHours", [](const chim::Config& argConfig) { return argConfig.seat.durationGameHours; }},
    };

    constexpr ReadableSetting<bool> FLAG_SETTINGS[] = {
        {"Audio.Spatial", [](const chim::Config& argConfig) { return argConfig.audio.spatial; }},
        {"Audio.PauseWithMenus", [](const chim::Config& argConfig) { return argConfig.audio.pauseWithMenus; }},
        {"LipSync.BetterFacialAnimations", [](const chim::Config& argConfig) { return argConfig.lipSync.betterFacialAnimations; }},
        {"Dialogue.RechatOffWhileSneaking", [](const chim::Config& argConfig) { return argConfig.rechatOffWhileSneaking; }},
        {"Chat.ShowRecentContext", [](const chim::Config& argConfig) { return argConfig.chatShowRecentContext; }},
    };

    constexpr ReadableSetting<std::string> TEXT_SETTINGS[] = {
        {"Dialogue.RechatMode", [](const chim::Config& argConfig) { return argConfig.rechatMode; }},
        {"Connection.ApiUrl", [](const chim::Config& argConfig) { return argConfig.apiUrl; }},
        {"Connection.SocketUrl", [](const chim::Config& argConfig) { return argConfig.socketUrl; }},
    };

    // Optional mods the MCM reports: the name scripts pass and the DLL that mod loads.
    struct Dependency {
        std::string_view name;
        const char*      moduleName;
    };

    constexpr Dependency DEPENDENCIES[] = {
        {"PrismaUI", "PrismaUI.dll"},
        {"BetterFacialAnimations", BFA_PLUGIN_NAME ".dll"},
    };

    // Papyrus may hand a string back in another letter case (its string table ignores case), so
    // names are compared without case.
    bool sameName(std::string_view argLeft, std::string_view argRight) {
        return std::ranges::equal(argLeft, argRight, [](unsigned char argA, unsigned char argB) { return std::tolower(argA) == std::tolower(argB); });
    }

    // Reads argName from argTable. A name that is not allowlisted is logged and gives argFallback.
    template <class T, std::size_t N>
    T readSetting(const ReadableSetting<T> (&argTable)[N], std::string_view argName, T argFallback, std::string_view argKind) {
        for (const auto& setting : argTable) {
            if (sameName(setting.name, argName)) {
                return setting.read(chim::Config::get());
            }
        }
        spdlog::warn("papyrus_config_read_refused kind={} setting={}", argKind, argName);
        return argFallback;
    }

}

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
        argVm->RegisterFunction("notifyInspectFailed", SCRIPT_NAME, notifyInspectFailed, false);
        argVm->RegisterFunction("beginApproachIssue", SCRIPT_NAME, beginApproachIssue, false);
        argVm->RegisterFunction("noteApproachIssued", SCRIPT_NAME, noteApproachIssued, false);
        argVm->RegisterFunction("approachOwned", SCRIPT_NAME, approachOwned, false);
        argVm->RegisterFunction("beginApproachClear", SCRIPT_NAME, beginApproachClear, false);
        argVm->RegisterFunction("finishApproachClear", SCRIPT_NAME, finishApproachClear, false);
        argVm->RegisterFunction("notifyComeCloser", SCRIPT_NAME, notifyComeCloser, false);
        argVm->RegisterFunction("comeCloserCurrent", SCRIPT_NAME, comeCloserCurrent, false);
        argVm->RegisterFunction("toastCurrent", SCRIPT_NAME, toastCurrent, false);
        argVm->RegisterFunction("toastMayRelease", SCRIPT_NAME, toastMayRelease, false);
        argVm->RegisterFunction("toastStopOwned", SCRIPT_NAME, toastStopOwned, false);
        argVm->RegisterFunction("noteToastIdle", SCRIPT_NAME, noteToastIdle, false);
        argVm->RegisterFunction("notifyToast", SCRIPT_NAME, notifyToast, false);
        argVm->RegisterFunction("inspectApproachCurrent", SCRIPT_NAME, inspectApproachCurrent, false);
        // The MCM readers only read Config, the socket's locked client ID and loaded DLLs, never game
        // state, so they run without waiting for the main thread and a page opens without delay.
        argVm->RegisterFunction("getConfigNumber", SCRIPT_NAME, getConfigNumber, true);
        argVm->RegisterFunction("getConfigFlag", SCRIPT_NAME, getConfigFlag, true);
        argVm->RegisterFunction("getConfigText", SCRIPT_NAME, getConfigText, true);
        argVm->RegisterFunction("getPluginVersion", SCRIPT_NAME, getPluginVersion, true);
        argVm->RegisterFunction("isServerConnected", SCRIPT_NAME, isServerConnected, true);
        argVm->RegisterFunction("isDependencyLoaded", SCRIPT_NAME, isDependencyLoaded, true);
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

    bool Papyrus::inspectTarget(RE::Actor* argNpc, RE::Actor* argTarget, const std::string& argActionId, const std::string& argHelperToken) {
        // The VM takes the arguments. A false return means the helper will not call back.
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !argNpc || !argTarget || argHelperToken.empty()) {
            return false;
        }
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        auto* args = RE::MakeFunctionArguments(std::move(argNpc), std::move(argTarget), RE::BSFixedString(argActionId), RE::BSFixedString(argHelperToken));
        if (!vm->DispatchStaticCall(HELPERS_SCRIPT, "InspectTarget", args, noResult)) {
            spdlog::warn("papyrus_call_failed script={} function=InspectTarget", HELPERS_SCRIPT);
            return false;
        }
        return true;
    }

    bool Papyrus::comeCloser(RE::Actor* argNpc, RE::Actor* argPlayer, const std::string& argToken) {
        // The helper measures or walks, then calls notifyComeCloser. False means that call will not happen.
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !argNpc || !argPlayer || argToken.empty()) {
            return false;
        }
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        auto* args = RE::MakeFunctionArguments(std::move(argNpc), std::move(argPlayer), RE::BSFixedString(argToken));
        if (!vm->DispatchStaticCall(HELPERS_SCRIPT, "ComeCloser", args, noResult)) {
            spdlog::warn("papyrus_call_failed script={} function=ComeCloser", HELPERS_SCRIPT);
            return false;
        }
        return true;
    }

    bool Papyrus::toast(RE::Actor* argNpc, const std::string& argToken) {
        // The helper requests the idles and calls notifyToast. False means that call will not happen.
        // A queued call is not evidence that either idle finished.
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !argNpc || argToken.empty()) {
            return false;
        }
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        auto* args = RE::MakeFunctionArguments(std::move(argNpc), RE::BSFixedString(argToken));
        if (!vm->DispatchStaticCall(HELPERS_SCRIPT, "Toast", args, noResult)) {
            spdlog::warn("papyrus_call_failed script={} function=Toast", HELPERS_SCRIPT);
            return false;
        }
        return true;
    }

    void Papyrus::releaseOwnedApproach(RE::Actor* argNpc, const std::string& argToken) {
        // The helper clears only when beginApproachClear still accepts this token.
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !argNpc || argToken.empty()) {
            return;
        }
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        auto* args = RE::MakeFunctionArguments(std::move(argNpc), RE::BSFixedString(argToken));
        if (!vm->DispatchStaticCall(HELPERS_SCRIPT, "ReleaseOwnedApproach", args, noResult)) {
            spdlog::warn("papyrus_call_failed script={} function=ReleaseOwnedApproach", HELPERS_SCRIPT);
        }
    }

    // Registered with the game-thread flag, so the target is read where the NPC stands now.
    bool Papyrus::sendActionObservation(RE::StaticFunctionTag*, RE::Actor* argNpc, RE::Actor* argTarget, std::string argActionId) {
        return DialogueActions::get().sendObservation(argNpc, argTarget, argActionId);
    }

    bool Papyrus::requestActionDialogue(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argActionId) {
        return DialogueActions::get().requestDialogue(argNpc, argActionId);
    }

    bool Papyrus::notifyInspectFailed(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argActionId, std::string argHelperToken,
        std::string argReason) {
        // Forwards the helper's failure. DialogueActions checks the token before it removes the pending inspect.
        return DialogueActions::get().notifyInspectFailed(argNpc, argActionId, argHelperToken, argReason);
    }

    bool Papyrus::beginApproachIssue(RE::StaticFunctionTag*, RE::Actor* actor, RE::Actor* target, std::string token, std::string actionId) {
        // Check the feature's request and the shared slot immediately before the engine call.
        const bool current = actionId.empty() ? ComeCloser::get().isCurrent(actor, token) :
            DialogueActions::get().isInspectCurrent(actor, actionId, token);
        return current && ActorApproach::beginIssue(actor, target, token);
    }

    bool Papyrus::noteApproachIssued(RE::StaticFunctionTag*, RE::Actor* argActor, std::string argToken) {
        // Marks the offset this token just issued so a later clear can prove it is ours.
        return ActorApproach::noteIssued(argActor, argToken);
    }

    bool Papyrus::approachOwned(RE::StaticFunctionTag*, RE::Actor* argActor, std::string argToken) {
        // The bounded wait stops when this token no longer owns the actor.
        return ActorApproach::owns(argActor, argToken);
    }

    bool Papyrus::beginApproachClear(RE::StaticFunctionTag*, RE::Actor* argActor, std::string argToken) {
        // True only for the token that still owns an offset on the current load and chain.
        return ActorApproach::beginClear(argActor, argToken);
    }

    void Papyrus::finishApproachClear(RE::StaticFunctionTag*, RE::Actor* argActor, std::string argToken) {
        // The script calls this immediately after ClearKeepOffsetFromActor and EvaluatePackage.
        ActorApproach::finishClear(argActor, argToken);
    }

    void Papyrus::notifyComeCloser(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argToken, std::string argReason) {
        // Arrival is decided from the distance read in ComeCloser, not from this string alone.
        ComeCloser::get().onResult(argNpc, argToken, argReason);
    }

    bool Papyrus::comeCloserCurrent(RE::StaticFunctionTag*, RE::Actor* actor, std::string token) {
        // Rechecks the bound walk without changing the movement slot.
        return ComeCloser::get().isCurrent(actor, token);
    }

    bool Papyrus::toastCurrent(RE::StaticFunctionTag*, RE::Actor* actor, std::string token) {
        // Rechecks the bound toast before the helper waits or requests the release idle.
        return Toast::get().isCurrent(actor, token);
    }

    bool Papyrus::toastMayRelease(RE::StaticFunctionTag*, RE::Actor* actor, std::string token) {
        // The speaking window, or the cap, says the release idle may be requested.
        return Toast::get().mayRelease(actor, token);
    }

    bool Papyrus::toastStopOwned(RE::StaticFunctionTag*, RE::Actor* actor, std::string token) {
        // A cancelled toast may still request the release idle on this standing actor.
        return Toast::get().stopOwned(actor, token);
    }

    bool Papyrus::noteToastIdle(RE::StaticFunctionTag*, RE::Actor* actor, std::string token, std::int32_t idleId, bool accepted) {
        // idleId is the form the helper just passed to PlayIdle. accepted is that call's return value.
        return Toast::get().noteIdle(actor, token, static_cast<RE::FormID>(idleId), accepted);
    }

    void Papyrus::notifyToast(RE::StaticFunctionTag*, RE::Actor* actor, std::string token, std::string reason) {
        // dispatched records that the requests were made. It does not record a finished animation.
        Toast::get().onResult(actor, token, reason);
    }

    bool Papyrus::inspectApproachCurrent(RE::StaticFunctionTag*, RE::Actor* actor, std::string actionId, std::string token) {
        // A superseded helper may still release its own offset but cannot keep walking.
        return DialogueActions::get().isInspectCurrent(actor, actionId, token);
    }

    // The version the current connection's server reported in its health answer; "unknown" while
    // offline, before the answer, or when the server is older or answered something invalid.
    std::string Papyrus::getChimServerVersion(RE::StaticFunctionTag*) {
        return ServerHandshake::get().serverVersion();
    }

    // Config is loaded before the virtual machine exists and never written afterwards, so any thread
    // may read it; the allowlist keeps the MCM from reaching anything else.
    float Papyrus::getConfigNumber(RE::StaticFunctionTag*, std::string argSetting) {
        return readSetting(NUMBER_SETTINGS, argSetting, UNKNOWN_SETTING_NUMBER, "number");
    }

    bool Papyrus::getConfigFlag(RE::StaticFunctionTag*, std::string argSetting) {
        return readSetting(FLAG_SETTINGS, argSetting, false, "flag");
    }

    std::string Papyrus::getConfigText(RE::StaticFunctionTag*, std::string argSetting) {
        return readSetting(TEXT_SETTINGS, argSetting, std::string{}, "text");
    }

    // Version from the SKSE plugin declaration and commit from BuildInfo, as the startup log shows them.
    std::string Papyrus::getPluginVersion(RE::StaticFunctionTag*) {
        const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
        return std::format("{} ({})", plugin->GetVersion().string("."), BuildInfo::BUILD_COMMIT);
    }

    // The client ID is set only once the server's welcome arrived on the open socket and is cleared
    // when the link drops, so it is the plugin's own signal of a live connection.
    bool Papyrus::isServerConnected(RE::StaticFunctionTag*) {
        return !ServerSocket::get().clientId().empty();
    }

    // The same module lookup PrismaUI's API header and FacialAnimation make before using those mods.
    bool Papyrus::isDependencyLoaded(RE::StaticFunctionTag*, std::string argDependency) {
        for (const auto& dependency : DEPENDENCIES) {
            if (sameName(dependency.name, argDependency)) {
                return GetModuleHandleA(dependency.moduleName) != nullptr;
            }
        }
        spdlog::warn("papyrus_dependency_check_refused dependency={}", argDependency);
        return false;
    }
}
