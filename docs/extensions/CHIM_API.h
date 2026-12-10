// CHIM_API.h: C++ interface for SKSE plugins that extend CHIM 4 (chim.dll). Game API 1.
// PLANNED (build step 4): chim.dll does not send this interface yet. Spec: docs/extensions/game-api.md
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

    // Receives one push for the listener's extension, on the game thread. name is the push name
    // without the CHIM_Ext_<snake>_ prefix; json is a JSON object. Both are valid only during the call.
    using PushCallback = void (*)(const char* name, const char* json, void* context);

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

        // Same rules as CHIM_API.SetMouthBusy.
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

        // Removes a listener. Unknown handles are ignored.
        void (*removePushListener)(std::uint64_t handle);
    };
}
