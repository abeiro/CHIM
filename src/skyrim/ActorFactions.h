// Reads current faction membership for a live NPC without traversing or mutating faction lists.
// read() is the listener snapshot: ranks for its own guild manifest. readNearbyMemberships() is
// separate and returns only allowlisted Skyrim.esm local form IDs, never ranks.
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

        // Game thread. Confirmed memberships of one live NPC in the nearby allowlist, as Skyrim.esm
        // local form IDs and nothing else. Nothing when argActor fails the same checks as read().
        // An empty vector means no membership was confirmed. Ranks are not returned.
        static std::optional<std::vector<RE::FormID>> readNearbyMemberships(RE::Actor* argActor, RE::FormID argExpectedRef);
    };
}
