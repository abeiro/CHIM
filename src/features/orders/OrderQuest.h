// The companion order records and the only code that changes them: it fills and clears the
// quest's two aliases, sets the order mode global and creates and deletes the Wait marker. The
// records come from exactly one set: CHIM_CompanionOrders.esp while that earlier plugin is loaded
// (saves made with it keep working), otherwise the order records inside CHIM.esp. Every method
// except qualify() and disableMode() runs on the canonical player update, from CompanionOrders.
// Nothing here touches another quest, alias, package, faction or an actor's base record, or the
// record set that was not selected. It keeps a ledger of what it wrote in the current world, and
// clears or deletes only that.

#pragma once

#include <cstdint>

namespace chim {
    // Owns CHIM_OrderQuest and its two aliases: "OrderedActor" (alias 0) and "WaitPoint" (alias 1).
    class OrderQuest {
    public:
        // One complete set of order records: the plugin that holds them and their local FormIDs.
        struct RecordSet {
            const char* pluginName;
            RE::FormID modeId;
            RE::FormID followId;
            RE::FormID waitId;
            RE::FormID questId;
        };

        // The earlier separate plugin. Used whenever it is loaded, so existing saves keep their records.
        static constexpr RecordSet LEGACY_RECORDS{"CHIM_CompanionOrders.esp", 0x800, 0x801, 0x802, 0x803};

        // The order records built into CHIM.esp, next to its MCM quest (0x800) and voice type (0x801).
        static constexpr RecordSet CONSOLIDATED_RECORDS{"CHIM.esp", 0x802, 0x803, 0x804, 0x805};

        // The value of CHIM_OrderMode, which selects the alias package that may run.
        enum class Mode : std::uint8_t { NONE = 0, FOLLOW = 1, WAIT = 2 };

        // The outcome of one cleanup step: everything owned is gone, it must wait for the actor or
        // marker to be loaded, or the owned state is no longer what CHIM wrote and is left alone.
        enum class Release : std::uint8_t { DONE, PENDING, FAILED };

        // kDataLoaded, once: selects the record set (the legacy plugin when it is loaded, otherwise
        // CHIM.esp), then checks the exact executable, the two native alias helpers and the exact
        // shape of the selected records. Orders stay unavailable when any check fails; a selected
        // set that fails is never replaced by the other one.
        bool qualify();

        // True once qualify() passed.
        bool isQualified() const { return fill != nullptr; }

        // Game thread: turns the order mode off, so neither owned package can run. Writes only CHIM's
        // own global and works without qualification, which a saved order on another runtime needs.
        void disableMode();

        // Starts the quest once per world; true while it runs and its aliases can be used.
        bool ensureRunning();

        // A load or new game replaced the world: the ledger named objects of the old world and is
        // dropped. The next release() instead scrubs the saved fill of the actor alias, and only
        // clears (never deletes) a saved Wait marker, whose creation CHIM cannot prove.
        void onWorldReplaced();

        // True when no owned state is left: both aliases empty, nothing in the ledger.
        bool isClean() const;

        // True when argActor may take a new order now: loaded, enabled, alive, in no combat or scene,
        // not a teammate or commanded, with an AI process, in no quest alias and running no CHIM package.
        // With argOwned, the actor must instead be the ledger's actor holding exactly CHIM's alias.
        bool isEligible(RE::Actor& argActor, bool argOwned) const;

        // True while argActor is the ledger's actor and still holds CHIM's exact alias entry, other
        // quests' entries allowed.
        bool holdsOrder(RE::Actor& argActor) const;

        // True when argActor is also in an alias of another quest.
        bool isShared(RE::Actor& argActor) const { return isQualified() && entries(argActor).foreign > 0; }

        // Fills alias 0 with argActor, checks the result and records it in the ledger. Needs a clean
        // quest and the mode off.
        bool bind(RE::Actor& argActor);

        // Sets the mode to follow. argActor was just bound.
        bool follow(RE::Actor& argActor);

        // Creates the Wait marker where argActor stands, records it, fills alias 1 and sets the mode to
        // wait. argActor was just bound.
        bool wait(RE::Actor& argActor);

        // One step towards no owned state: mode off; alias 0 cleared only while it holds the ledger's
        // actor (or, in a scrub, an actor with CHIM's exact entry), loaded; that actor's three package
        // slots free of CHIM packages; alias 1 cleared; the recorded marker disabled and deleted.
        Release release();

    private:
        using Fill = void (*)(RE::TESQuest*, std::uint32_t, RE::TESObjectREFR*);
        using Clear = void (*)(RE::TESQuest*, RE::BGSBaseAlias*);

        // A reference CHIM wrote in this world: its handle and the FormID it had then.
        struct Owned {
            RE::ObjectRefHandle handle;
            RE::FormID formId = 0;

            // True while the entry is recorded.
            explicit operator bool() const { return static_cast<bool>(handle); }
        };

        // What one actor's alias list holds: CHIM's entry (with exactly both owned packages) and others.
        struct AliasEntries {
            bool own = false;
            bool ownExact = false;
            std::size_t foreign = 0;
        };

        // The reference alias argId holds, or an empty handle.
        RE::ObjectRefHandle binding(std::uint32_t argId) const;

        // CHIM's entry and the number of other quests' entries in argActor's alias list.
        AliasEntries entries(RE::Actor& argActor) const;

        // True when argMarker holds alias 1 with no package, and no other alias.
        bool holdsMarkerAlias(RE::TESObjectREFR& argMarker) const;

        // True when the selected, current or run-once package of argActor is one of CHIM's.
        bool runsOwnPackage(RE::Actor& argActor) const;

        Fill fill = nullptr;
        Clear clear = nullptr;
        RE::TESQuest* quest = nullptr;
        RE::BGSRefAlias* actorAlias = nullptr;
        RE::BGSRefAlias* markerAlias = nullptr;
        RE::TESPackage* followPackage = nullptr;
        RE::TESPackage* waitPackage = nullptr;
        // Found by qualify() before the other checks, so disableMode() works on an unqualified runtime.
        RE::TESGlobal* mode = nullptr;
        RE::TESBoundObject* markerBase = nullptr;
        bool startRequested = false;

        // The ledger of the current world. Each entry stays until its removal was confirmed.
        Owned boundActor;
        Owned releasedActor;
        Owned createdMarker;
        // Set by onWorldReplaced() until the saved aliases are empty.
        bool scrub = false;
    };
}
