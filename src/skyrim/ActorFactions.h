// Reads current membership and ranks for a small set of named guilds.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace chim {
    struct ActorFactionRank {
        RE::FormID localId;
        std::int32_t rank;
    };

    struct ActorFactionReading {
        // All IDs in this initial manifest belong to Skyrim.esm.
        std::vector<ActorFactionRank> guilds;
        bool complete = true;
    };

    class ActorFactions {
    public:
        // Reads a live NPC on the game thread and returns values with no engine pointers.
        static std::optional<ActorFactionReading> read(RE::Actor* actor, RE::FormID expectedRef);
    };
}
