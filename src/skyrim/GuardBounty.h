// Reads a live guard's jurisdiction and player bounty on Skyrim's main thread.
#pragma once

#include <cstdint>
#include <optional>

namespace chim {
    struct GuardBountyReading {
        RE::FormID factionId = 0;
        std::optional<std::int32_t> total;
    };

    class GuardBounty {
    public:
        // The caller must verify the input's session and pass the originally selected actor.
        // An empty result means guard eligibility could not be established. An eligible guard can
        // have an unknown bounty, including when the game reports no crime faction.
        static std::optional<GuardBountyReading> read(RE::Actor* selectedListener, RE::FormID listenerId);
    };
}
