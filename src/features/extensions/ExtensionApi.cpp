// ExtensionApi implementation. Natives copy their arguments and check them on the calling Papyrus thread; anything
// that touches the game or a view runs on the game thread. Names and keys are lowered first, because Papyrus may hand
// back a string in another case.

#include "features/extensions/ExtensionApi.h"

#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "features/extensions/ExtensionActions.h"
#include "features/extensions/ExtensionSync.h"
#include "features/extensions/NpcOverrides.h"
#include "features/npcs/NpcControl.h"
#include "features/references/ReferenceResolver.h"
#include "net/ApiClient.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/GameTask.h"
#include "ui/BackgroundLifeView.h"
#include "ui/BrowserView.h"
#include "ui/ChatView.h"
#include "ui/ConfigManagerView.h"
#include "ui/ConfirmationView.h"
#include "ui/HistoryView.h"
#include "ui/InteractView.h"
#include "ui/MasterMenuView.h"
#include "ui/SettingsView.h"
#include "ui/UtilitiesView.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <regex>
#include <vector>

namespace chim {
    namespace {
        // Number of UTF-8 characters in argText (continuation bytes are not counted).
        std::size_t characterCount(const std::string& argText) {
            return static_cast<std::size_t>(std::count_if(argText.begin(), argText.end(), [](char argByte) {
                return (static_cast<unsigned char>(argByte) & 0xC0) != 0x80;
            }));
        }

        // The numeric parts of a version such as "1.2.0" ("1.2.0-beta" reads as 1.2.0); missing parts are 0.
        std::vector<long long> versionParts(const std::string& argVersion) {
            std::vector<long long> parts;
            std::size_t            start = 0;
            while (start <= argVersion.size()) {
                const auto dot = argVersion.find('.', start);
                const auto piece = argVersion.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
                long long  value = 0;
                std::from_chars(piece.data(), piece.data() + piece.size(), value);
                parts.push_back(value);
                if (dot == std::string::npos) {
                    break;
                }
                start = dot + 1;
            }
            return parts;
        }

        // True when argVersion is at least argMinimum, part by part.
        bool versionAtLeast(const std::string& argVersion, const std::string& argMinimum) {
            auto have = versionParts(argVersion);
            auto need = versionParts(argMinimum);
            const auto size = std::max(have.size(), need.size());
            have.resize(size, 0);
            need.resize(size, 0);
            return have >= need;
        }
    }

    ExtensionApi& ExtensionApi::get() {
        static ExtensionApi instance;
        return instance;
    }

    void ExtensionApi::bind(RE::BSScript::IVirtualMachine* argVm) {
        // true: callable from any Papyrus thread; these only read caches or copy their arguments. false: the native
        // reads game objects or opens a view, so it keeps normal VM scheduling and checks the thread itself.
        argVm->RegisterFunction("GetApiVersion", SCRIPT_NAME, getApiVersion, true);
        argVm->RegisterFunction("GetApiLevel", SCRIPT_NAME, getApiLevel, true);
        argVm->RegisterFunction("BeginOverride", SCRIPT_NAME, beginOverride, true);
        argVm->RegisterFunction("EndOverride", SCRIPT_NAME, endOverride, true);
        argVm->RegisterFunction("ReleaseActor", SCRIPT_NAME, releaseActor, true);
        argVm->RegisterFunction("ResumeActor", SCRIPT_NAME, resumeActor, true);
        argVm->RegisterFunction("Confirm", SCRIPT_NAME, confirm, false);
        argVm->RegisterFunction("GetExtensionStatus", SCRIPT_NAME, getExtensionStatus, true);
        argVm->RegisterFunction("GetExtensionVersion", SCRIPT_NAME, getExtensionVersion, true);
        argVm->RegisterFunction("IsExtensionEnabled", SCRIPT_NAME, isExtensionEnabled, true);
        argVm->RegisterFunction("GetExtensionSetting", SCRIPT_NAME, getExtensionSetting, true);
        argVm->RegisterFunction("SetActorState", SCRIPT_NAME, setActorState, true);
        argVm->RegisterFunction("ClearActorState", SCRIPT_NAME, clearActorState, true);
        argVm->RegisterFunction("CompleteRequest", SCRIPT_NAME, completeRequest, true);
        argVm->RegisterFunction("GetHostilesNearPlayer", SCRIPT_NAME, getHostilesNearPlayer, false);
        argVm->RegisterFunction("IsInputCaptured", SCRIPT_NAME, isInputCaptured, false);
        spdlog::info("chim_api_registered script={} version={} level={}", SCRIPT_NAME, API_VERSION, API_LEVEL);
    }

    void ExtensionApi::sendModEvent(const std::string& argName, const std::string& argText, float argNumber, std::uint32_t argSender) {
        // The event source is engine state, so the event always leaves from a game task.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::warn("mod_event_skipped event={} reason=no_task_interface", argName);
            return;
        }
        GameTask::add(tasks, [argName, argText, argNumber, argSender]() {
            auto* source = SKSE::GetModCallbackEventSource();
            if (!source) {
                spdlog::warn("mod_event_skipped event={} reason=no_event_source", argName);
                return;
            }
            auto* sender = argSender ? RE::TESForm::LookupByID(argSender) : nullptr;
            SKSE::ModCallbackEvent event{RE::BSFixedString(argName.c_str()), RE::BSFixedString(argText.c_str()), argNumber, sender};
            source->SendEvent(&event);
        });
    }

    void ExtensionApi::onLoadReady() {
        // Facts of the old load are forgotten; the server drops them with its session.
        {
            std::lock_guard lock(mutex);
            actorStates.clear();
        }
        spdlog::info("chim_api_ready epoch={}", LoadEpoch::ready());
        sendModEvent(READY_EVENT, "", static_cast<float>(API_VERSION));
        // Removals the last sync listed and this game has not heard yet, after CHIM_Ready.
        ExtensionSync::get().sendRemovedEvents();
    }

    void ExtensionApi::onMenuChanged(const std::string& argMenuName, bool argOpening) {
        // The main menu and loading screens before a game come with no script listening, so they are not sent.
        if (!LoadEpoch::isReady(LoadEpoch::ready())) {
            return;
        }
        sendModEvent(argOpening ? MENU_OPENED_EVENT : MENU_CLOSED_EVENT, argMenuName, 0.0f);
    }

    std::int32_t ExtensionApi::hostilesNearPlayer(float argRadius) {
        // Loaded actors live in the high process list; walking the cell grid with TES::ForEachReference crashes in
        // interiors on 1.6.1170, so it is not used.
        if (!ActorCondition::onMainThread() || !std::isfinite(argRadius) || argRadius < 1.0f || argRadius > MAX_HOSTILE_RADIUS ||
            !LoadEpoch::isReady(LoadEpoch::ready())) {
            return -1;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* processLists = RE::ProcessLists::GetSingleton();
        if (!player || !processLists) {
            return -1;
        }
        const auto   origin = player->GetPosition();
        std::int32_t count = 0;
        for (auto& handle : processLists->highActorHandles) {
            const auto actor = handle.get();
            if (!actor || actor->IsPlayerRef() || actor->IsDeleted() || actor->IsDisabled() || actor->IsDead() || !actor->Is3DLoaded()) {
                continue;
            }
            const auto distance = origin.GetDistance(actor->GetPosition());
            if (std::isfinite(distance) && distance <= argRadius && (actor->IsHostileToActor(player) || actor->IsInCombat())) {
                ++count;
            }
        }
        return count;
    }

    bool ExtensionApi::inputCaptured() {
        // Each of these windows takes the keyboard while it is open.
        return ChatView::isVisible() || ConfirmationView::isVisible() || InteractView::isVisible() || MasterMenuView::isVisible() ||
            SettingsView::isVisible() || ConfigManagerView::isVisible() || HistoryView::isVisible() || BrowserView::isVisible() ||
            BackgroundLifeView::isVisible() || UtilitiesView::isVisible();
    }

    void ExtensionApi::onServerConnected() {
        sendModEvent(SERVER_CONNECTED_EVENT, "", 0.0f);
    }

    void ExtensionApi::onServerLost() {
        sendModEvent(SERVER_LOST_EVENT, "", 0.0f);
    }

    void ExtensionApi::onPlayerUpdate() {
        // Ends the open question on its timeout (-1), or as cancelled when a menu, a pause or a load took it away.
        std::uint64_t dialogToken = 0;
        int           answer = 0;
        const char*   reason = nullptr;
        {
            std::lock_guard lock(mutex);
            if (!question) {
                return;
            }
            dialogToken = question->dialogToken;
            if (!LoadEpoch::isReady(question->epoch)) {
                reason = "load";
            } else if (std::chrono::steady_clock::now() >= question->deadline) {
                answer = -1;
                reason = "timeout";
            } else if (!ConfirmationView::isAnswerable(dialogToken, ConfirmationView::Kind::EXTENSION)) {
                reason = "interrupted";
            }
        }
        if (reason) {
            ConfirmationView::close(dialogToken, ConfirmationView::Kind::EXTENSION);
            finishQuestion(dialogToken, answer, reason);
        }
    }

    void ExtensionApi::onGameEnding() {
        // The scripts that asked belong to the old game, so nothing is sent; ConfirmationView closes its own dialog.
        std::lock_guard lock(mutex);
        if (question) {
            spdlog::info("chim_api_confirm_dropped token={} reason=load", question->token);
            question.reset();
        }
    }

    bool ExtensionApi::askAction(std::uint32_t argNpc, const std::string& argText, std::chrono::seconds argTimeout, std::function<void(int)> argDone) {
        return openQuestion(argNpc, argText, "action", argTimeout, std::move(argDone));
    }

    bool ExtensionApi::openQuestion(std::uint32_t argNpc, const std::string& argText, const std::string& argToken, std::chrono::seconds argTimeout,
        std::function<void(int)> argDone) {
        // One question at a time; ConfirmationView refuses while any other dialog or menu owns the screen.
        const auto epoch = LoadEpoch::ready();
        if (!LoadEpoch::isReady(epoch)) {
            return false;
        }
        std::uint64_t dialogToken = 0;
        {
            std::lock_guard lock(mutex);
            if (question) {
                spdlog::info("chim_api_confirm_refused token={} reason=question_open", argToken);
                return false;
            }
            dialogToken = nextDialogToken++;
        }
        if (!ConfirmationView::openExtension(dialogToken, epoch, argText, &ExtensionApi::onQuestionAnswered)) {
            spdlog::info("chim_api_confirm_refused token={} reason=view_unavailable", argToken);
            return false;
        }
        std::lock_guard lock(mutex);
        question = Question{dialogToken, epoch, argToken, argNpc, std::chrono::steady_clock::now() + argTimeout, std::move(argDone)};
        spdlog::info("chim_api_confirm_shown token={} npc={:08X}", argToken, argNpc);
        return true;
    }

    void ExtensionApi::finishQuestion(std::uint64_t argDialogToken, int argAnswer, const char* argReason) {
        // Only the open question's own token ends it, so a late answer of an older one changes nothing.
        Question ended;
        {
            std::lock_guard lock(mutex);
            if (!question || question->dialogToken != argDialogToken) {
                return;
            }
            ended = std::move(*question);
            question.reset();
        }
        spdlog::info("chim_api_confirm_answered token={} answer={} reason={}", ended.token, argAnswer, argReason);
        if (ended.done) {
            ended.done(argAnswer);
            return;
        }
        sendModEvent(CONFIRMED_EVENT, ended.token, static_cast<float>(argAnswer), ended.npc);
    }

    void ExtensionApi::onQuestionAnswered(std::uint64_t argDialogToken, std::uint64_t, bool argAccepted) {
        get().finishQuestion(argDialogToken, argAccepted ? 1 : 0, "answered");
    }

    bool ExtensionApi::postActorState(std::uint32_t argActorId, const std::string& argKey, const std::string& argText, std::int32_t argTtlSeconds) {
        // Tied to the ready load and its session, like every other game post.
        const auto epoch = LoadEpoch::ready();
        const auto session = LoadEpoch::sessionOf(epoch);
        if (!session) {
            return false;
        }
        nlohmann::json body = {{"playthrough_id", session->playthroughId}, {"session_id", session->sessionId},
            {"rid", ReferenceResolver::toRid(argActorId)}, {"key", argKey}, {"text", argText}, {"ttl_seconds", argTtlSeconds}};
        return ApiClient::get().post(ACTOR_STATE_PATH, std::move(body), [argKey](const ApiResponse& argResponse) {
            if (!argResponse.withdrawn && argResponse.status != 200) {
                spdlog::warn("actor_state_failed key={} status={} error={}", argKey, argResponse.status, argResponse.error);
            }
        }, epoch);
    }

    std::int32_t ExtensionApi::getApiVersion(RE::StaticFunctionTag*) {
        return API_VERSION;
    }

    std::int32_t ExtensionApi::getApiLevel(RE::StaticFunctionTag*) {
        return API_LEVEL;
    }

    bool ExtensionApi::beginOverride(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argKey, std::string argValue, std::string argScopeId) {
        // The scope id keeps its case: it is the plugin's own name.
        if (!argNpc || argNpc->IsPlayerRef()) {
            spdlog::warn("npc_override_refused source=papyrus reason=actor");
            return false;
        }
        return NpcOverrides::get().begin(argNpc->GetFormID(), Text::folded(argKey), Text::folded(argValue), argScopeId, NpcOverrides::Source::Papyrus);
    }

    bool ExtensionApi::endOverride(RE::StaticFunctionTag*, std::string argScopeId) {
        return NpcOverrides::get().end(argScopeId, NpcOverrides::Source::Papyrus);
    }

    bool ExtensionApi::releaseActor(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argScopeId) {
        return NpcControl::get().release(argNpc, argScopeId);
    }

    bool ExtensionApi::resumeActor(RE::StaticFunctionTag*, std::string argScopeId) {
        return NpcControl::get().resume(argScopeId);
    }

    bool ExtensionApi::confirm(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argText, std::string argToken) {
        return get().confirmQuestion(argNpc, std::move(argText), std::move(argToken), {});
    }

    bool ExtensionApi::confirmQuestion(RE::Actor* argNpc, std::string argText, std::string argToken, std::function<void(int)> argDone) {
        // Off the game thread the question is opened by a game task: True then means "asked", and a refusal arrives
        // as CHIM_Confirmed (or argDone) with 0, which plugins already treat as cancelled.
        const auto characters = characterCount(argText);
        if (!argNpc || characters == 0 || characters > MAX_CONFIRM_TEXT_CHARACTERS || argToken.size() > MAX_CONFIRM_TOKEN_BYTES) {
            spdlog::warn("chim_api_confirm_refused reason=arguments characters={} token_bytes={}", characters, argToken.size());
            return false;
        }
        const auto npc = argNpc->GetFormID();
        if (ActorCondition::onMainThread()) {
            return openQuestion(npc, argText, argToken, CONFIRM_TIMEOUT, std::move(argDone));
        }
        GameTask::add(SKSE::GetTaskInterface(), [this, npc, text = std::move(argText), token = std::move(argToken), done = std::move(argDone)]() mutable {
            const bool answered = static_cast<bool>(done);
            auto       refused = done;
            if (openQuestion(npc, text, token, CONFIRM_TIMEOUT, std::move(done))) {
                return;
            }
            if (answered) {
                refused(0);
            } else {
                sendModEvent(CONFIRMED_EVENT, token, 0.0f, npc);
            }
        });
        return true;
    }

    std::int32_t ExtensionApi::getExtensionStatus(RE::StaticFunctionTag*, std::string argId) {
        return ExtensionSync::get().statusCode(Text::folded(argId));
    }

    std::string ExtensionApi::getExtensionVersion(RE::StaticFunctionTag*, std::string argId) {
        return ExtensionSync::get().version(Text::folded(argId));
    }

    bool ExtensionApi::isExtensionEnabled(RE::StaticFunctionTag*, std::string argId, std::string argMinVersion) {
        // Code 2 is enabled; "" accepts any version.
        constexpr int ENABLED = 2;
        const auto id = Text::folded(argId);
        auto& sync = ExtensionSync::get();
        return sync.statusCode(id) == ENABLED && (argMinVersion.empty() || versionAtLeast(sync.version(id), argMinVersion));
    }

    std::string ExtensionApi::getExtensionSetting(RE::StaticFunctionTag*, std::string argId, std::string argKey) {
        // Strings as they are; booleans, numbers and anything else as JSON text.
        const auto value = ExtensionSync::get().setting(Text::folded(argId), Text::folded(argKey));
        if (!value || value->is_null()) {
            return {};
        }
        return value->is_string() ? value->get<std::string>() : value->dump();
    }

    bool ExtensionApi::setActorState(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argKey, std::string argText, std::int32_t argTtlSeconds) {
        // The fact is remembered until it expires, so ClearActorState can answer whether it was set.
        static const std::regex KEY(R"(^[a-z][a-z0-9]*(-[a-z0-9]+)*\.[a-z][a-z0-9_]{0,31}$)");
        const auto key = Text::folded(argKey);
        const auto characters = characterCount(argText);
        if (!argNpc || !std::regex_match(key, KEY) || characters == 0 || characters > MAX_ACTOR_STATE_TEXT_CHARACTERS || argTtlSeconds < 1 ||
            argTtlSeconds > MAX_ACTOR_STATE_TTL_SECONDS) {
            spdlog::warn("actor_state_refused key={} characters={} ttl_seconds={}", key.substr(0, 100), characters, argTtlSeconds);
            return false;
        }
        const auto actorId = argNpc->GetFormID();
        auto&      self = get();
        {
            std::lock_guard lock(self.mutex);
            const auto now = std::chrono::steady_clock::now();
            std::erase_if(self.actorStates, [now](const auto& argEntry) {
                return !LoadEpoch::isReady(argEntry.second.first) || argEntry.second.second <= now;
            });
            if (self.actorStates.size() >= MAX_ACTOR_STATES && !self.actorStates.contains({actorId, key})) {
                spdlog::warn("actor_state_refused key={} reason=full", key);
                return false;
            }
        }
        if (!self.postActorState(actorId, key, argText, argTtlSeconds)) {
            spdlog::info("actor_state_refused key={} reason=not_queued", key);
            return false;
        }
        std::lock_guard lock(self.mutex);
        self.actorStates[{actorId, key}] = {LoadEpoch::ready(), std::chrono::steady_clock::now() + std::chrono::seconds(argTtlSeconds)};
        return true;
    }

    bool ExtensionApi::clearActorState(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argKey) {
        // Only a fact this load set and that has not expired is removed on the server.
        if (!argNpc) {
            return false;
        }
        const auto actorId = argNpc->GetFormID();
        const auto key = Text::folded(argKey);
        auto&      self = get();
        {
            std::lock_guard lock(self.mutex);
            const auto found = self.actorStates.find({actorId, key});
            if (found == self.actorStates.end()) {
                return false;
            }
            const bool live = LoadEpoch::isReady(found->second.first) && found->second.second > std::chrono::steady_clock::now();
            self.actorStates.erase(found);
            if (!live) {
                return false;
            }
        }
        return self.postActorState(actorId, key, "", 0);
    }

    bool ExtensionApi::completeRequest(RE::StaticFunctionTag*, std::string argRequestId, std::string argStatus, std::string argDetail) {
        return ExtensionActions::get().complete(argRequestId, Text::folded(argStatus), argDetail);
    }

    std::int32_t ExtensionApi::getHostilesNearPlayer(RE::StaticFunctionTag*, float argRadius) {
        // Registered for the game thread, where the process list may be read.
        return hostilesNearPlayer(argRadius);
    }

    bool ExtensionApi::isInputCaptured(RE::StaticFunctionTag*) {
        // Registered for the game thread, where the views change their state.
        return inputCaptured();
    }
}
