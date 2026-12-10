// CHIM_API.h: shared C++ interface for SKSE plugins that extend CHIM 4 (chim.dll) or CHIM Turbo
// (CHIMTurbo.dll). Game API 1, available from level 1. This file is the source of truth in
// CHIM_4 docs/extensions/; both products ship an identical copy. Spec: docs/extensions/cpp-api.md
#pragma once

#include <cstdint>

namespace RE {
    class Actor;
}

namespace ChimApi {
    // SKSE plugin names that send the interface message. Register a listener for both.
    inline constexpr const char* SENDER_CHIM = "CHIM";
    inline constexpr const char* SENDER_TURBO = "CHIMTurbo";

    // SKSE message type of the interface message: the characters 'CHIA'.
    inline constexpr std::uint32_t MESSAGE_INTERFACE = 0x43484941;

    // Receives one push addressed to the listener's extension, on the game thread.
    using PushCallback = void (*)(const char* name, const char* json, void* context);

    // Function table sent once at kPostPostLoad. The pointer stays valid until the process exits.
    // Fields are only ever appended; read `size` before using a field added after this version.
    struct ChimApiV1 {
        // sizeof the struct the host built.
        std::uint32_t size;
        // Same value as CHIM_API.GetApiLevel().
        std::uint32_t level;
        // "chevo" or "turbo".
        const char* host;

        // Same rules as CHIM_API.SendContextEvent. actors and roles hold count entries.
        bool (*sendContextEvent)(const char* eventType, RE::Actor* const* actors, const char* const* roles,
                                 std::uint32_t count, const char* payloadJson);

        // Same rules as CHIM_API.RequestComment. detailsJson may be nullptr.
        bool (*requestComment)(RE::Actor* speaker, const char* commentId, const char* detailsJson);

        // Same rules as CHIM_API.SetActorState. valueJson nullptr or "" clears the key.
        bool (*setActorState)(RE::Actor* actor, const char* key, const char* valueJson, std::uint32_t ttlSeconds);

        // Same codes as CHIM_API.GetExtensionStatus.
        int (*extensionStatus)(const char* id);

        // Adds a listener for pushes to extensionId. Returns a handle, or 0 when refused.
        std::uint64_t (*addPushListener)(const char* extensionId, PushCallback callback, void* context);

        // Removes a listener. Unknown handles are ignored.
        void (*removePushListener)(std::uint64_t handle);
    };
}
