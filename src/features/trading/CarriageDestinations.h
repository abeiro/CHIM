// The stock carriage markers named by CarriageSystemScript on quest DialogueCarriageSystem
// (Skyrim.esm 00017F01). One call reads the one property that matches an exact English destination
// name and returns the placed reference it points at now, plus that marker's worldspace and
// position. GraniteHill and Heljarchen are on the same script and are not part of this set. This
// reader changes nothing and does not travel. Call it on the game thread.

#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace chim {
    // Reads one live carriage destination. It keeps no state of its own.
    class CarriageDestinations {
    public:
        // The reference the script property resolved to, and where that marker is now. Position and
        // worldspace come from this reference, so a later arrival check does not trust coordinates
        // supplied from outside the game.
        struct Destination {
            RE::ObjectRefHandle marker;
            RE::FormID markerId = 0;
            RE::FormID worldspaceId = 0;
            RE::NiPoint3 position{};
        };

        // Game thread. argName is the English destination, such as "Whiterun" or "Shor's Stone".
        // The script property is that same name with spaces and apostrophes removed. Nothing when the
        // name is not in the stock set, or the property is missing, disabled, deleted, unplaced, or
        // has no exterior worldspace and finite position.
        static std::optional<Destination> resolve(std::string_view argName);

        // Game thread. Snapshots the destinations the live carriage quest can resolve now.
        static std::vector<std::pair<std::string_view, Destination>> available();

        // Game thread. The stock quest has no active driver or waiting carriage trip.
        static bool idle();
    };
}
