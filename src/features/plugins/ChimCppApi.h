// The C++ interface other SKSE plugins use instead of CHIM_API Papyrus calls (docs/plugins/game-api.md, "C++ API").
// At kPostPostLoad chim.dll sends one SKSE message from sender "CHIM": type ChimApi::MESSAGE_INTERFACE with a pointer to
// the ChimApiV2 table of CHIM_API.h, a byte copy of docs/plugins/CHIM_API.h. Each table entry checks and copies its
// arguments and calls the same code as the matching CHIM_API native. This class also keeps the push listeners that hear
// a plugin's mod events and its actions run in game.

#pragma once

#include "features/plugins/CHIM_API.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace chim {
    // The one C++ interface table of chim.dll and its push listeners. Public methods are safe from any thread unless noted.
    class ChimCppApi {
    public:
        // Most listeners at once, and most context events and turns queued for the game thread at once.
        static constexpr std::size_t MAX_LISTENERS = 64;
        static constexpr std::size_t MAX_QUEUED_CALLS = 64;
        // Most route calls waiting for the server at once, and the largest call body.
        static constexpr std::size_t MAX_ROUTE_CALLS = 16;
        static constexpr std::size_t MAX_ROUTE_BYTES = 64 * 1024;
        static constexpr std::size_t MAX_ROUTE_PATH_BYTES = 512;
        static constexpr auto ROUTE_PATH = "/api/v1/plugins/route";

        // Returns the shared instance. It lives for the whole process, so the table pointer handed out stays valid.
        static ChimCppApi& get();

        // Main thread at kPostPostLoad: sends the table to every plugin listening to sender "CHIM". Once only.
        void announce();

        // True when an SKSE plugin listens for pushes to argPluginId.
        bool hasListener(const std::string& argPluginId);

        // Game thread: calls every listener of argPluginId with one push. A listener that throws is logged and kept.
        void deliver(const std::string& argPluginId, ChimApi::PushKind argKind, const std::string& argName, const std::string& argJson);

    private:
        // One registered listener.
        struct Listener {
            std::uint64_t         handle = 0;
            std::string           pluginId;
            ChimApi::PushCallback callback = nullptr;
            void*                 context = nullptr;
        };

        ChimCppApi();

        // Takes one place on the game-thread queue of context events and turns; false when it is full.
        bool reserveCall();

        // Gives the place back after the call was refused, or queues its release behind the call's own game task.
        void finishCall(bool argQueued);

        // The table entries. Each logs why it refuses; see CHIM_API.h for their rules.
        static bool sendContextEvent(const char* argEventType, RE::Actor* const* argActors, const char* const* argRoles, std::uint32_t argCount,
            const char* argPayloadJson);
        static bool requestTurn(RE::Actor* argSpeaker, const char* argEventType, const char* argDetailsJson, bool argInCombat,
            ChimApi::TurnResultCallback argCallback, void* argContext);
        static bool setMouthBusy(RE::Actor* argActor, bool argBusy);
        static bool setActorState(RE::Actor* argActor, const char* argKey, const char* argText, std::uint32_t argTtlSeconds);
        static int pluginStatus(const char* argId);
        static std::size_t pluginSetting(const char* argId, const char* argKey, char* argBuffer, std::size_t argBufferSize);
        static std::uint64_t addPushListener(const char* argPluginId, ChimApi::PushCallback argCallback, void* argContext);
        static void removePushListener(std::uint64_t argHandle);
        static bool isMouthBusy(RE::Actor* argActor);
        static bool beginOverride(RE::Actor* argActor, const char* argKey, const char* argValue, const char* argScopeId);
        static bool endOverride(const char* argScopeId);
        static bool releaseActor(RE::Actor* argActor, const char* argScopeId);
        static bool resumeActor(const char* argScopeId);
        static bool confirm(RE::Actor* argActor, const char* argText, const char* argToken, ChimApi::ConfirmCallback argCallback, void* argContext);
        static std::size_t pluginVersion(const char* argId, char* argBuffer, std::size_t argBufferSize);
        static bool isPluginEnabled(const char* argId, const char* argMinVersion);
        static bool clearActorState(RE::Actor* argActor, const char* argKey);
        static bool completeRequest(const char* argRequestId, const char* argStatus, const char* argDetail);
        static int hostilesNearPlayer(float argRadius);
        static bool isInputCaptured();
        static bool callRoute(const char* argPluginId, const char* argMethod, const char* argPath, const char* argQueryJson,
            const char* argBodyJson, ChimApi::RouteCallback argCallback, void* argContext);

        ChimApi::ChimApiV2         table{};
        bool                       announced = false;
        std::mutex                 mutex;
        // Under mutex: the listeners and the next handle to hand out.
        std::vector<Listener>      listeners;
        std::uint64_t              nextHandle = 1;
        // Context events and turns queued for the game thread and not run yet.
        std::atomic<std::size_t>   queuedCalls{0};
        // Route calls sent and not answered yet.
        std::atomic<std::size_t>   routeCalls{0};
    };
}
