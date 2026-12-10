// CHIM_API.h: C++ interface for SKSE plugins that extend CHIM 4 (chim.dll). Game API 1, level 1.
// chim.dll sends it at kPostPostLoad from game API level 1. Spec: docs/extensions/game-api.md, "C++ API".
#pragma once

#include <cstddef>
#include <cstdint>

namespace RE {
    class Actor;
}

namespace ChimApi {
    // SKSE plugin name that sends the interface message.
    inline constexpr const char* SENDER_CHIM = "CHIM";

    // SKSE message type of the interface message: the characters 'CHIA'.
    inline constexpr std::uint32_t MESSAGE_INTERFACE = 0x43484941;

    // What one push to a listener carries.
    enum class PushKind : std::uint32_t {
        // game()->sendModEvent() of the listener's extension. name is the part after CHIM_Ext_<snake>_; json is
        // {"str_arg": "<text>", "num_arg": <number>}. The Papyrus mod event is sent as well.
        MOD_EVENT = 1,
        // An extension action run in game. name is the action's wire name; json is {"request_id", "actor_form_id",
        // "target_form_id" (0 for none), "value", "args_json"}. Answer with completeRequest. While the extension has a
        // listener, the action goes here instead of <script>.OnChimAction.
        ACTION = 2,
    };

    // Receives one push for the listener's extension, on the game thread. name and json are valid only during the call.
    using PushCallback = void (*)(PushKind kind, const char* name, const char* json, void* context);

    // Hears the answer to confirm on the game thread: 1 allowed, 0 cancelled or not shown, -1 no answer in 30 seconds.
    using ConfirmCallback = void (*)(int answer, void* context);

    // Function table sent once at kPostPostLoad. The pointer stays valid until the process exits.
    // Fields are only appended; check size before reading a field added after this version.
    struct ChimApiV1 {
        // sizeof the struct chim.dll built.
        std::uint32_t size;
        // Same value as CHIM_API.GetApiLevel().
        std::uint32_t level;

        // Same rules as CHIM_API.SendContextEvent. actors and roles hold count entries, at most 16.
        bool (*sendContextEvent)(const char* eventType, RE::Actor* const* actors, const char* const* roles,
                                 std::uint32_t count, const char* payloadJson);

        // Same rules as CHIM_API.RequestComment. detailsJson may be nullptr.
        bool (*requestComment)(RE::Actor* speaker, const char* eventType, const char* detailsJson);

        // Same rules as CHIM_API.SetMouthBusy. False only for a null actor.
        bool (*setMouthBusy)(RE::Actor* actor, bool busy);

        // Same rules as CHIM_API.SetActorState. text nullptr or "" clears the key.
        bool (*setActorState)(RE::Actor* actor, const char* key, const char* text, std::uint32_t ttlSeconds);

        // Same codes as CHIM_API.GetExtensionStatus.
        int (*extensionStatus)(const char* id);

        // Writes the setting as NUL-terminated text into buffer and returns its full length.
        // Returns 0 when unknown. A result >= bufferSize means the copy was cut.
        std::size_t (*extensionSetting)(const char* id, const char* key, char* buffer, std::size_t bufferSize);

        // Adds a listener for pushes to extensionId. Returns a handle, or 0 when refused.
        std::uint64_t (*addPushListener)(const char* extensionId, PushCallback callback, void* context);

        // Removes a listener. Unknown handles are ignored. A call already running on the game thread may still finish.
        void (*removePushListener)(std::uint64_t handle);

        // Same rules as CHIM_API.IsMouthBusy.
        bool (*isMouthBusy)(RE::Actor* actor);

        // Same rules as CHIM_API.BeginOverride and CHIM_API.EndOverride.
        bool (*beginOverride)(RE::Actor* actor, const char* key, const char* value, const char* scopeId);
        bool (*endOverride)(const char* scopeId);

        // Same rules as CHIM_API.ReleaseActor and CHIM_API.ResumeActor.
        bool (*releaseActor)(RE::Actor* actor, const char* scopeId);
        bool (*resumeActor)(const char* scopeId);

        // Same rules as CHIM_API.Confirm. With callback the answer goes to it instead of the CHIM_Confirmed mod event;
        // a prompt that could not be shown after a true return answers 0.
        bool (*confirm)(RE::Actor* actor, const char* text, const char* token, ConfirmCallback callback, void* context);

        // Same as CHIM_API.GetExtensionVersion, written like extensionSetting.
        std::size_t (*extensionVersion)(const char* id, char* buffer, std::size_t bufferSize);

        // Same rules as CHIM_API.IsExtensionEnabled. minVersion nullptr or "" accepts any version.
        bool (*isExtensionEnabled)(const char* id, const char* minVersion);

        // Same rules as CHIM_API.ClearActorState.
        bool (*clearActorState)(RE::Actor* actor, const char* key);

        // Same rules as CHIM_API.CompleteRequest.
        bool (*completeRequest)(const char* requestId, const char* status, const char* detail);

        // Same as CHIM_API.GetHostilesNearPlayer. Game thread only; -1 on any other thread.
        int (*hostilesNearPlayer)(float radius);

        // Same as CHIM_API.IsInputCaptured. Game thread only; false on any other thread.
        bool (*isInputCaptured)();
    };
}
