// Scoped changes to how CHIM treats one NPC during a plugin's scene (docs/extensions/server-api.md, "Overrides"):
// mute, busy, listen_distance and comment_cooldown. A plugin starts one with CHIM_API.BeginOverride, or its server
// half with game()->beginOverride (RPC ext.override). Every override ends on EndOverride with the same scope, on a
// game load and when the player moves to another place (interior cell or worldspace), so a scene that ends badly
// never leaves the NPC changed.
//
// This class is also the one place that tells the server about an NPC's busy and mute state: after every change
// of an override or of a busy-mouth mark it posts the NPC's flags (POST extensions/actor-flags).

#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace chim {
    // The one override registry of the plugin. Public methods are safe from any thread unless noted.
    class NpcOverrides {
    public:
        static constexpr auto KEY_MUTE = "mute";
        static constexpr auto KEY_BUSY = "busy";
        static constexpr auto KEY_LISTEN_DISTANCE = "listen_distance";
        static constexpr auto KEY_COMMENT_COOLDOWN = "comment_cooldown";
        static constexpr auto FLAGS_PATH = "/api/v1/extensions/actor-flags";
        static constexpr std::size_t MAX_OVERRIDES = 256;
        static constexpr std::size_t MAX_SCOPE_ID_BYTES = 64;
        static constexpr int MIN_LISTEN_DISTANCE = 64;
        static constexpr int MAX_LISTEN_DISTANCE = 4096;
        static constexpr int MAX_COMMENT_COOLDOWN_SECONDS = 3600;

        // Returns the shared instance. It lives for the whole process.
        static NpcOverrides& get();

        // Starts an override of argKey with argValue on argActorId for argScopeId in the ready load. The same scope,
        // actor and key replace the earlier value. argSource ("papyrus" or "server") is logged. False when a value is
        // refused, no load is ready or MAX_OVERRIDES are active.
        bool begin(std::uint32_t argActorId, const std::string& argKey, const std::string& argValue, const std::string& argScopeId,
            const char* argSource);

        // Ends every override of argScopeId. True when one was active.
        bool end(const std::string& argScopeId, const char* argReason);

        // True while argActorId has an active mute override.
        bool isMuted(std::uint32_t argActorId);

        // True while argActorId has an active busy override. Busy-mouth marks are MouthBusy's.
        bool isBusy(std::uint32_t argActorId);

        // The listen distance for argActorId: its newest listen_distance override, else argDefault.
        float listenDistance(std::uint32_t argActorId, float argDefault);

        // Game thread, after every player cell change: ends the overrides begun in another place.
        void onPlayerCellChanged();

        // Posts argActorId's flags after a change, when it has a flag now or had one in the last post of this load.
        void reportActor(std::uint32_t argActorId);

    private:
        // One active override.
        struct Entry {
            std::uint32_t actorId = 0;
            std::string   key;
            std::string   value;
            std::string   scopeId;
            std::uint64_t epoch = 0;
            // The player's place when it began; 0 until the game thread read it.
            std::uint32_t place = 0;
            // Higher is newer; the newest entry of an actor and key wins.
            std::uint64_t order = 0;
        };

        NpcOverrides() = default;

        // Under mutex: drops entries of an earlier load.
        void pruneStale();

        // Under mutex: the newest value of argKey on argActorId, or nothing.
        std::optional<std::string> valueOf(std::uint32_t argActorId, const char* argKey) const;

        // Game thread: the player's place, the interior cell or else the worldspace; 0 when unknown.
        static std::uint32_t playerPlace();

        std::mutex         mutex;
        std::vector<Entry> entries;
        std::uint64_t      nextOrder = 1;
        // Under mutex: actors whose last post had a flag set, and the load it was sent in.
        std::unordered_set<std::uint32_t> flagged;
        std::uint64_t                     flaggedEpoch = 0;
    };
}
