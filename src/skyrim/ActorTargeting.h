// Stateless game-object helpers for dialogue targets: form and reference names,
// a placed reference's plugin provenance, and the player-to-target reach check.
// Game thread only: every helper reads live game objects.

#pragma once

#include "requests.h"

#include <cstdint>
#include <optional>
#include <string>

namespace chim {
    // Read-only queries on game forms and actors. Holds no state.
    class ActorTargeting {
    public:
        // A dialogue target must be loaded and within this many units of the player.
        static constexpr float MAX_TARGET_DISTANCE = 4096.0f;

        // A form's display name, or nullopt when it has none (reported as null).
        static std::optional<std::string> formName(const RE::TESForm* argForm);

        // Copies a game string, or nullopt when it is missing or empty.
        static std::optional<std::string> textOrNull(const char* argText);

        // Stable provenance of a placed reference: its defining plugin (the first
        // source file) must own the reference's runtime form ID, as a regular
        // plugin (24-bit local ID) or a light plugin (FE, 12-bit local ID).
        // Returns an allowlisted error code, or nullptr on success.
        static const char* referenceProvenance(const RE::TESObjectREFR* argRef, ReferenceProvenance& argOut);

        // The target shares the player's current cell and is within
        // MAX_TARGET_DISTANCE. Checked at capture and again at presentation; the
        // target is never substituted. Returns the distance, or a negative value.
        static float targetReach(const RE::PlayerCharacter* argPlayer, const RE::Actor* argActor);
    };
}
