// The engine's own functions that fill and clear one reference alias of a quest, as the companion
// orders and the Background Life slots use them. They have no version-independent address, so they
// are found only on runtime 1.6.1170 and only after each function's own bytes match the build they
// were checked against. The rest of the executable may differ (an unpacked Steamless copy for
// debugging, for example), since only these two functions are called.

#pragma once

#include <cstdint>
#include <optional>

namespace chim {
    // Finds and checks the two alias helpers.
    class QuestAliasHelpers {
    public:
        using Fill = void (*)(RE::TESQuest*, std::uint32_t, RE::TESObjectREFR*);
        using Clear = void (*)(RE::TESQuest*, RE::BGSBaseAlias*);

        // The two checked functions.
        struct Helpers {
            Fill fill = nullptr;
            Clear clear = nullptr;
        };

        // Any thread, normally at kDataLoaded: the helpers when the runtime is 1.6.1170 and both
        // functions match their recorded bytes, or nothing. A refusal is logged as
        // "<argLogPrefix>_unavailable reason=unsupported_runtime" or "reason=helper_fingerprint".
        static std::optional<Helpers> find(const char* argLogPrefix);

        // Game thread: moves argActor's alias entry of argQuest to the front of its alias list
        // (ExtraAliasInstanceArray) and says whether it moved. The engine looks for an alias package
        // in the order of that list, not by quest priority, so another mod's alias filled earlier
        // would otherwise win (My Home Is Your Home's did, under a lower-priority quest).
        static bool putFirst(RE::Actor& argActor, const RE::TESQuest* argQuest);
    };
}
