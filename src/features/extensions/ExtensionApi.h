// The game API for CHIM 4 plugins (docs/extensions/game-api.md): the CHIM_API Papyrus natives this class owns and
// the mod events plugins listen for. The reference script is papyrus/Source/CHIM_API.psc, a byte copy of
// docs/extensions/CHIM_API.psc. Natives that reuse older implementations are bound by their owners: Papyrus
// (SendContextEvent, RequestComment, SetMouthBusy, IsMouthBusy) and PluginActions (the action registry).
//
// Mod events sent here: CHIM_Ready, CHIM_ExtensionsReady, CHIM_ServerConnected, CHIM_ServerLost, CHIM_Confirmed and
// CHIM_Ext_<snake>_<name>. CHIM_SpeechStarted and CHIM_SpeechStopped stay with CHIM_Helpers, unchanged.

#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace chim {
    // The CHIM_API natives and plugin mod events. Public methods are safe from any thread unless noted.
    class ExtensionApi {
    public:
        static constexpr auto SCRIPT_NAME = "CHIM_API";
        // Game API version and the additive level within it (versioning.md).
        static constexpr std::int32_t API_VERSION = 1;
        static constexpr std::int32_t API_LEVEL = 0;

        static constexpr auto READY_EVENT = "CHIM_Ready";
        static constexpr auto EXTENSIONS_READY_EVENT = "CHIM_ExtensionsReady";
        static constexpr auto SERVER_CONNECTED_EVENT = "CHIM_ServerConnected";
        static constexpr auto SERVER_LOST_EVENT = "CHIM_ServerLost";
        static constexpr auto CONFIRMED_EVENT = "CHIM_Confirmed";

        static constexpr auto ACTOR_STATE_PATH = "/api/v1/extensions/actor-state";
        static constexpr std::size_t MAX_CONFIRM_TEXT_CHARACTERS = 200;
        static constexpr std::size_t MAX_CONFIRM_TOKEN_BYTES = 128;
        static constexpr auto CONFIRM_TIMEOUT = std::chrono::seconds(30);
        static constexpr std::size_t MAX_ACTOR_STATE_TEXT_CHARACTERS = 160;
        static constexpr std::int32_t MAX_ACTOR_STATE_TTL_SECONDS = 3600;
        static constexpr std::size_t MAX_ACTOR_STATES = 256;

        // Returns the shared instance. It lives for the whole process.
        static ExtensionApi& get();

        // SKSE Papyrus callback, from Papyrus::registerFunctions: binds this class's CHIM_API natives.
        static void bind(RE::BSScript::IVirtualMachine* argVm);

        // Any thread: queues the mod event argName with argText and argNumber, sent on the game thread. argSender
        // is a form ID sent as the event's sender, or 0 for none.
        static void sendModEvent(const std::string& argName, const std::string& argText, float argNumber, std::uint32_t argSender = 0);

        // Game thread, once each load or new game is ready: sends CHIM_Ready.
        void onLoadReady();

        // The server socket came up or went away: sends CHIM_ServerConnected or CHIM_ServerLost.
        void onServerConnected();
        void onServerLost();

        // Game thread, after each player update: ends a Confirm question that timed out or lost the screen.
        void onPlayerUpdate();

        // Any thread, when a load begins: a waiting Confirm question is answered as cancelled.
        void onGameEnding();

        // Game thread: asks Allow or Cancel for an extension action with confirmation "prisma_action". argDone hears
        // the answer once on the game thread (1 allowed, 0 cancelled or interrupted, -1 no answer within argTimeout);
        // a load drops the question without an answer. False when the prompt cannot be shown now.
        bool askAction(std::uint32_t argNpc, const std::string& argText, std::chrono::seconds argTimeout, std::function<void(int)> argDone);

    private:
        // The one Confirm question shown at a time.
        struct Question {
            std::uint64_t                         dialogToken = 0;
            std::uint64_t                         epoch = 0;
            std::string                           token;
            std::uint32_t                         npc = 0;
            std::chrono::steady_clock::time_point deadline;
            // Set for an action's question: hears the answer instead of the CHIM_Confirmed mod event.
            std::function<void(int)>              done;
        };

        ExtensionApi() = default;

        // Game thread: shows the Allow and Cancel question for CHIM_API.Confirm, or with argDone for an action. False
        // when it cannot be shown.
        bool openQuestion(std::uint32_t argNpc, const std::string& argText, const std::string& argToken, std::chrono::seconds argTimeout = CONFIRM_TIMEOUT,
            std::function<void(int)> argDone = {});

        // Ends the open question with argAnswer (1 allowed, 0 cancelled, -1 timed out): sends CHIM_Confirmed, or tells
        // an action's question its answer.
        void finishQuestion(std::uint64_t argDialogToken, int argAnswer, const char* argReason);

        // ConfirmationView's answer handler, on the game thread.
        static void onQuestionAnswered(std::uint64_t argDialogToken, std::uint64_t argEpoch, bool argAccepted);

        // Posts one actor state fact, or its removal when argText is empty. False when it could not be queued.
        bool postActorState(std::uint32_t argActorId, const std::string& argKey, const std::string& argText, std::int32_t argTtlSeconds);

        // The CHIM_API natives this class binds. Each checks its arguments and logs why it refuses.
        static std::int32_t getApiVersion(RE::StaticFunctionTag*);
        static std::int32_t getApiLevel(RE::StaticFunctionTag*);
        static bool beginOverride(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argKey, std::string argValue, std::string argScopeId);
        static bool endOverride(RE::StaticFunctionTag*, std::string argScopeId);
        static bool releaseActor(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argScopeId);
        static bool resumeActor(RE::StaticFunctionTag*, std::string argScopeId);
        static bool confirm(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argText, std::string argToken);
        static std::int32_t getExtensionStatus(RE::StaticFunctionTag*, std::string argId);
        static std::string getExtensionVersion(RE::StaticFunctionTag*, std::string argId);
        static bool isExtensionEnabled(RE::StaticFunctionTag*, std::string argId, std::string argMinVersion);
        static std::string getExtensionSetting(RE::StaticFunctionTag*, std::string argId, std::string argKey);
        static bool setActorState(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argKey, std::string argText, std::int32_t argTtlSeconds);
        static bool clearActorState(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argKey);
        static bool completeRequest(RE::StaticFunctionTag*, std::string argRequestId, std::string argStatus, std::string argDetail);

        std::mutex              mutex;
        std::optional<Question> question;
        std::uint64_t           nextDialogToken = 1;
        // Under mutex: (actor, key) to the expiry of a fact set this load, so ClearActorState knows whether it was set.
        std::map<std::pair<std::uint32_t, std::string>, std::pair<std::uint64_t, std::chrono::steady_clock::time_point>> actorStates;
    };
}
