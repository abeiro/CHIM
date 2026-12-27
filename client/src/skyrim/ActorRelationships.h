// Reads the relationship records (RELA) of an NPC's base record for registration (npc.relationships).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace chim {
    // One relationship record, seen from the NPC that was read.
    struct ActorRelationship {
        // The other NPC's base record.
        RE::FormID   otherBase = 0;
        std::string  otherName;
        // The other NPC's member in the record: "parent" (the record's first NPC) or "child" (its second).
        std::string  role;
        // The association's title for the other NPC's member and sex ("Father", "Daughter", "Wife"); may be empty.
        std::string  label;
        // The association type has the family flag.
        bool         family = false;
        // -4 (Archnemesis) to 4 (Lover), as the game's relationship rank.
        std::int32_t rank = 0;
    };

    class ActorRelationships {
    public:
        static constexpr std::size_t MAX_RELATIONSHIPS = 64;
        static constexpr std::size_t MAX_TEXT_LENGTH = 64;

        // Game thread. The records of argBase (the actor's base, or for a run-time base the plugin record its face
        // comes from), at most MAX_RELATIONSHIPS. Records whose other NPC is a run-time form are left out.
        static std::vector<ActorRelationship> readAll(const RE::TESNPC& argBase);
    };
}
