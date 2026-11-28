// Owns the passive Terminator View and scopes each reply to its target and load.
#pragma once

#include "core/LoadEpoch.h"
#include <atomic>
#include <nlohmann/json.hpp>

namespace chim {
    class NpcView {
    public:
        // Creates the view and subscribes to target changes without registering a key.
        static void init();
        // Releases the Master Menu's input before toggling the passive overlay.
        static void toggleFromMenu();
        // Closes the view and retires pending reads before a different load can display.
        static void close();
        // True while the passive view is shown (game thread); the CHIM menu shows it as On or Off.
        static bool isVisible() { return isOpen; }

    private:
        // Updates scope after the current crosshair pick has settled on the game thread.
        static void updateTarget();
        // Only explicit UI fields and request numbers are sent to Prisma.
        static void sendState(const char* argStatus, const nlohmann::json& argData = nullptr);

        static inline void* prisma = nullptr;
        static inline std::uint64_t view = 0;
        static inline std::atomic<std::uint64_t> latestPage{0};
        static inline std::atomic<std::uint64_t> request{0};
        static inline std::atomic<bool> listening{false};
        static inline std::atomic<bool> targetUpdateQueued{false};
        static inline std::uint64_t page = 0;
        static inline std::uint64_t opening = 0;
        static inline bool compatible = false;
        static inline bool isOpen = false;
        static inline RE::ObjectRefHandle observed;
        static inline std::int64_t observedCharacter = 0;
        static inline LoadSession session;
    };
}
