// Sends an NPC's point-of-view scan (PerceptionScan) to the server, which keeps the newest one for that NPC's replies
// (chevo NpcPerception). It rides on a direct line to the NPC as npc_perception, and is posted on its own to
// /api/v1/perception when the player activates the NPC. Only while the server advertises npc_perception and
// [Perception] Enabled is on. A direct line rescans an NPC only when it changed cell, moved RESCAN_DISTANCE units,
// or RESCAN_GAME_MINUTES passed since its last scan; otherwise the server keeps using the stored one.
#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace chim {
    class NpcPerception {
    public:
        static constexpr float RESCAN_DISTANCE = 300.0f;
        static constexpr float RESCAN_GAME_MINUTES = 10.0f;

        static NpcPerception& get();

        // Game thread, while building a direct line to argNpc: the npc_perception value to add, or nothing when the
        // feature is off, the server does not read it, nothing changed since the last scan, or the scan failed.
        std::optional<nlohmann::json> forDialogue(RE::Actor* argNpc);

        // Game thread, after the player activated argNpc by hand: scans it now and posts the scan.
        void onActivated(RE::Actor* argNpc);

    private:
        NpcPerception() = default;

        struct LastScan {
            std::uint32_t cellId = 0;
            RE::NiPoint3  position;
            float         gameDays = 0.0f;
        };

        // Scans argNpc with the configured cone and range; nothing when it cannot.
        static std::optional<nlohmann::json> scan(RE::Actor* argNpc);
        bool due(RE::Actor& argNpc, float argGameDays);
        void remember(RE::Actor& argNpc, float argGameDays);

        std::mutex                                  mutex;
        std::unordered_map<std::uint32_t, LastScan> last;
    };
}
