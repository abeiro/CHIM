// The player's followers as the game's follower system sees them: whether an NPC is an active
// follower, one that could be recruited, or neither, and the two vanilla steps CHIM may take on
// their behalf (recruiting through DialogueFollower, and ending a follower's wait). Follower
// frameworks such as AFT, EFF or NFF replace DialogueFollowerScript and keep using the same
// factions, global and WaitingForPlayer value, so going through them respects those mods.

#pragma once

#include <cstdint>

namespace chim {
    // Reads and drives the vanilla follower system. Game thread only.
    class PlayerFollowers {
    public:
        // Where an NPC stands with the follower system.
        enum class Standing : std::uint8_t {
            // Not a follower and cannot be recruited as one.
            NONE,
            // In PotentialFollowerFaction, but not following the player now.
            POTENTIAL,
            // Follows the player through its own follower package: in CurrentFollowerFaction, or a
            // player teammate (a quest companion such as Serana).
            ACTIVE,
        };

        // Where argActor stands with the follower system now.
        static Standing standingOf(RE::Actor& argActor);

        // True when DialogueFollower may recruit one more follower now, by the same rule as the
        // vanilla recruitment dialogue (PlayerFollowerCount below 1), and its script is bound.
        static bool canRecruit();

        // Queues DialogueFollowerScript.SetFollower(argActor), as the vanilla "Follow me" dialogue
        // does. Returns false, and logs why, when the call could not be queued.
        static bool recruit(RE::Actor& argActor);

        // Clears WaitingForPlayer on an active follower told to wait by its follower system, so its
        // own follow package runs again (what DialogueFollowerScript.FollowerFollow() does). Returns
        // true when the value was set and changed.
        static bool resumeFollowing(RE::Actor& argActor);

    private:
        // Skyrim.esm records of the vanilla follower system.
        static constexpr RE::FormID DIALOGUE_FOLLOWER_QUEST = 0x000750BA;
        static constexpr RE::FormID PLAYER_FOLLOWER_COUNT = 0x000BCCAE;
        static constexpr RE::FormID POTENTIAL_FOLLOWER_FACTION = 0x0005C84D;
        static constexpr RE::FormID CURRENT_FOLLOWER_FACTION = 0x0005C84E;
        // The script DialogueFollower carries, also when a follower framework replaces it.
        static constexpr auto FOLLOWER_SCRIPT = "DialogueFollowerScript";
    };
}
