// Reads the current ordinary spells of a loaded Skyrim NPC on the game thread.
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace chim {
    struct LearnedSpell {
        RE::FormID formId;
        std::string name;
        std::string plugin;
    };

    struct ActorSpellReading {
        std::vector<LearnedSpell> spells;
        bool complete = true;
    };

    class ActorSpells {
    public:
        // An unavailable actor or unqualified runtime has no observation.
        static std::optional<ActorSpellReading> read(RE::Actor* argActor);
    };
}
