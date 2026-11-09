// Reads a bounded sample of loose world references from one loaded NPC's cell.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    struct NearbyLooseItem {
        std::uint32_t refId;
        std::uint32_t baseId;
        std::string name;
        std::string type;
        float distance;
    };

    struct NearbyLooseItemsReading {
        std::uint32_t cellId;
        bool partial = false;
        std::size_t visited = 0;
        std::size_t sightChecks = 0;
        std::vector<NearbyLooseItem> items;
    };

    class NearbyLooseItems {
    public:
        // Returns only plain data. Call with the current listener on the Skyrim main thread.
        static std::optional<NearbyLooseItemsReading> read(RE::Actor* listener, std::uint32_t expectedRef);
    };
}
