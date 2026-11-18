// Reads where an actor is, raw, as the Background Life server stores it: worldspace, cell, x/y/z,
// the engine's current location and the running AI package. Nothing is resolved here; the server
// turns the sample into a place and a map position.

#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string_view>

namespace chim {
    // Stateless reader of position samples. Every method must run on the game's main thread.
    class ActorPosition {
    public:
        // Returns one sample of argActor at argGamets:
        // {"rid", "gamets", "loaded", "interior", "worldspace_rid", "cell_rid", "location_rid",
        //  "x", "y", "z", "package": {"rid", "procedure"}}. Missing forms are null. An unloaded
        // persistent actor still has a saved cell and position, so it is read the same way.
        static nlohmann::json read(const RE::Actor& argActor, std::int64_t argGamets);

        // Returns the name of a package procedure, such as "Sandbox" or "Sleep", or an empty view
        // for a value outside the documented range.
        static std::string_view procedureName(RE::PACKAGE_PROCEDURE_TYPE argProcedure);
    };
}
