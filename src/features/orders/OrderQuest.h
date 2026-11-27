// One order slot: the companion order records of one NPC's order and the only code that changes
// them. CompanionOrders keeps one OrderQuest per slot, so several NPCs can hold orders at once; each
// slot has its own quest, mode global and packages and never reads or writes another slot's. It
// fills and clears the quest's two aliases, sets the order mode global and creates and deletes the Wait marker and the
// ground seat. Alias 1 holds the Wait marker, the furniture a Sit order uses, the ground seat
// CHIM placed when no furniture could be used, or the actor a targeted follow is tracking. The first slot's records come from exactly one
// set: CHIM_CompanionOrders.esp while that earlier plugin is loaded (saves made with it keep
// working), otherwise the first slot of CHIM.esp; the other slots exist only in CHIM.esp. A set built before the Sit package existed still
// serves Follow and Wait. A set without the follow-actor package still serves those orders and Sit.
// Every method except qualify() and disableMode() runs on the canonical
// player update, from CompanionOrders. Nothing here touches another quest, alias, package, faction
// or an actor's base record, or the record set that was not selected. It keeps a ledger of what it
// wrote in the current world, and clears or deletes only that.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace chim {
    // Owns CHIM_OrderQuest and its two aliases: "OrderedActor" (alias 0) and "WaitPoint" (alias 1, the
    // order's point: a Wait marker or a seat).
    class OrderQuest {
    public:
        // One complete set of order records: the plugin that holds them and their local FormIDs. The
        // Sit package came after the first four, and the follow-actor package came after Background
        // Life, so a plugin built before either one simply lacks that record. None of the earlier IDs move.
        struct RecordSet {
            const char* pluginName;
            RE::FormID modeId;
            RE::FormID followId;
            RE::FormID waitId;
            RE::FormID questId;
            RE::FormID sitId;
            // 0 when the set has no follow-actor package. CHIM.esp puts these after 0x86A.
            RE::FormID followActorId;
        };

        // The earlier separate plugin. Used whenever it is loaded, so existing saves keep their records.
        // 0x805 is the follow-actor package; an older copy of this plugin stops at 0x804.
        static constexpr RecordSet LEGACY_RECORDS{"CHIM_CompanionOrders.esp", 0x800, 0x801, 0x802, 0x803, 0x804, 0x805};

        // How many NPCs may hold an order at once: the order slots of CHIM.esp.
        static constexpr std::size_t SLOTS = 5;

        // The order slots built into CHIM.esp, next to its MCM quest (0x800) and voice type (0x801):
        // the first at 0x802, each further one five IDs later, in the same record order. The follow-actor
        // package of each slot is 0x86B onwards, after the Background Life block, so 0x802 to 0x86A stay.
        static constexpr std::array<RecordSet, SLOTS> CONSOLIDATED_SLOTS{{
            {"CHIM.esp", 0x802, 0x803, 0x804, 0x805, 0x806, 0x86B},
            {"CHIM.esp", 0x807, 0x808, 0x809, 0x80A, 0x80B, 0x86C},
            {"CHIM.esp", 0x80C, 0x80D, 0x80E, 0x80F, 0x810, 0x86D},
            {"CHIM.esp", 0x811, 0x812, 0x813, 0x814, 0x815, 0x86E},
            {"CHIM.esp", 0x816, 0x817, 0x818, 0x819, 0x81A, 0x86F},
        }};

        // The record set of slot argIndex (0 for the first): the legacy plugin's for the first slot while
        // argLegacy, CHIM.esp's otherwise.
        static const RecordSet& slotRecords(std::size_t argIndex, bool argLegacy) {
            return argIndex == 0 && argLegacy ? LEGACY_RECORDS : CONSOLIDATED_SLOTS[argIndex];
        }

        // The value of CHIM_OrderMode, which selects the alias package that may run.
        // FOLLOW_ACTOR follows the actor in alias 1. FOLLOW still follows the player.
        enum class Mode : std::uint8_t { NONE = 0, FOLLOW = 1, WAIT = 2, SIT = 3, FOLLOW_ACTOR = 4 };

        // The outcome of one cleanup step: everything owned is gone, it must wait for the actor or
        // marker to be loaded, or the owned state is no longer what CHIM wrote and is left alone.
        enum class Release : std::uint8_t { DONE, PENDING, FAILED };

        // kDataLoaded, once per slot: argRecords is the slot's record set (see slotRecords()), argSlot its
        // number for the log (1 for the first). Checks the exact shape of the slot's records, the runtime version and the
        // bytes of the two native alias helpers. The slot stays unavailable when any check fails; a
        // first slot that fails is never replaced by the other set. An extra slot whose records are
        // missing (a CHIM.esp built before the slots existed) is only logged. A set with no record at the Sit
        // ID qualifies for Follow and Wait only; any other record there fails the whole set. The
        // quest's priority is read, never changed: below 100 the set still qualifies, but without
        // the player teammate exception, and every player teammate is refused (see admitsTeammate()).
        bool qualify(const RecordSet& argRecords, std::uint32_t argSlot);

        // True once qualify() passed.
        bool isQualified() const { return fill != nullptr; }

        // True when argActor is a player teammate and the selected quest's priority is at least 100,
        // so CHIM's alias packages are evaluated before the follower quests'. Only then may a
        // teammate's other quest aliases be taken as its follower framework's. A set generated
        // before the priority change (priority 10) refuses every player teammate, with or without
        // another quest's alias.
        bool admitsTeammate(RE::Actor& argActor) const { return teammatePriority && argActor.IsPlayerTeammate(); }

        // True when the selected quest's priority is at least 100, so another quest's aliases on an
        // actor are allowed: CHIM's entry is put first in the actor's alias list on every package
        // change (QuestAliasHelpers::putFirst), which is the order the engine reads. A home mod's
        // alias (My Home Is Your Home) then no longer refuses an order. Below 100 they always refuse.
        bool admitsForeign() const { return teammatePriority; }

        // True once qualify() passed with the Sit package, so sit() and sitOnGround() can work. Set
        // once at kDataLoaded and only read afterwards.
        bool hasSit() const { return isQualified() && sitPackage != nullptr; }

        // True once qualify() passed with the follow-actor package. An older plugin leaves this false
        // and Follow, Wait, Sit and Release keep working.
        bool hasFollowActor() const { return isQualified() && followActorPackage != nullptr; }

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
        // not commanded, with an AI process, in no other quest's alias (unless admitsForeign(): under a
        // priority-100 quest CHIM's entry is put first, so a follower framework's or a home mod's alias is allowed) and
        // running no CHIM package. Under a lower-priority quest no player teammate is eligible.
        // With argOwned, the actor must instead be the ledger's actor holding exactly CHIM's alias,
        // and the same teammate and other-alias refusals apply.
        bool isEligible(RE::Actor& argActor, bool argOwned) const;

        // Why isEligible() refuses argActor, as a short log word, or nullptr when it is eligible.
        const char* ineligibility(RE::Actor& argActor, bool argOwned) const;

        // True while argActor is the ledger's actor and still holds CHIM's exact alias entry, other
        // quests' entries allowed.
        bool holdsOrder(RE::Actor& argActor) const;

        // True when argActor is in this slot's actor alias or runs one of this slot's packages, so
        // another slot must not take it.
        bool touches(RE::Actor& argActor) const { return isQualified() && (entries(argActor).own || runsOwnPackage(argActor)); }

        // The slot's number for the log (1 for the first), set by qualify().
        std::uint32_t slot() const { return slotNumber; }

        // True when argActor is also in an alias of another quest. With admitsForeign() (a
        // priority-100 quest) other quests' aliases do not count, since CHIM's entry is put first;
        // under a lower-priority quest they always count.
        bool isShared(RE::Actor& argActor) const { return isQualified() && !admitsForeign() && entries(argActor).foreign > 0; }

        // Game thread, during an order: puts CHIM's entry first again in argActor's alias list when a
        // load or another mod put it behind, and then re-evaluates the package. True when it moved.
        bool keepFirst(RE::Actor& argActor);

        // Fills alias 0 with argActor, checks the result and records it in the ledger. Needs a clean
        // quest and the mode off.
        bool bind(RE::Actor& argActor);

        // Sets the mode to follow. argActor was just bound.
        bool follow(RE::Actor& argActor);

        // Creates the Wait marker where argActor stands, records it, fills alias 1 and sets the mode to
        // wait. argActor was just bound.
        bool wait(RE::Actor& argActor);

        // Fills alias 1 with argTarget, an actor CHIM did not create, and sets the mode to follow that
        // actor. argActor was just bound. The target is never disabled or deleted. False without
        // hasFollowActor(), or when the target is the player or argActor.
        bool followActor(RE::Actor& argActor, RE::Actor& argTarget);

        // Fills alias 1 with argSeat, furniture CHIM did not create, and sets the mode to sit. argActor
        // was just bound, or its earlier point was cleared with clearPoint(). False without hasSit().
        bool sit(RE::Actor& argActor, RE::TESObjectREFR& argSeat);

        // Places a ground seat (the stock cross-legged sit marker) where argActor stands, records it,
        // fills alias 1 and sets the mode to sit. Used when no furniture can be reached. False without
        // hasSit().
        bool sitOnGround(RE::Actor& argActor);

        // True when the Sit package and the stock ground seat were found, so sitOnGround() can work.
        bool hasGroundSeat() const { return hasSit() && groundSeatBase != nullptr; }

        // The reference alias 1 holds now: the Wait marker, the seat, or nothing.
        RE::ObjectRefHandle point() const { return binding(MARKER_ALIAS); }

        // Turns the mode off and empties alias 1, deleting the point only when CHIM created it. Alias 0
        // keeps the actor, so another point can follow (a new seat, the Wait fallback, or Follow again).
        Release clearPoint();

        // One step towards no owned state: mode off; alias 0 cleared only while it holds the ledger's
        // actor (or, in a scrub, an actor with CHIM's exact entry, or the Follow and Wait entry a save
        // made before the Sit package may hold), loaded; that actor's three package slots free of CHIM
        // packages; alias 1 cleared; the recorded marker disabled and deleted.
        Release release();

    private:
        using Fill = void (*)(RE::TESQuest*, std::uint32_t, RE::TESObjectREFR*);
        static constexpr std::uint32_t MARKER_ALIAS = 1;
        using Clear = void (*)(RE::TESQuest*, RE::BGSBaseAlias*);

        // A reference CHIM wrote in this world: its handle and the FormID it had then.
        struct Owned {
            RE::ObjectRefHandle handle;
            RE::FormID formId = 0;

            // True while the entry is recorded.
            explicit operator bool() const { return static_cast<bool>(handle); }
        };

        // What one actor's alias list holds: CHIM's entry and others. ownExact: CHIM's entry carries
        // exactly the selected set's packages (Follow, Wait and, when the set has it, Sit). ownEarlier:
        // the set has Sit, and CHIM's entry carries exactly Follow and Wait, as a save made with the
        // same plugin before its Sit package was added may still hold it.
        struct AliasEntries {
            bool own = false;
            bool ownExact = false;
            bool ownEarlier = false;
            std::size_t foreign = 0;
        };

        // The reference alias argId holds, or an empty handle.
        RE::ObjectRefHandle binding(std::uint32_t argId) const;

        // CHIM's entry and the number of other quests' entries in argActor's alias list.
        AliasEntries entries(RE::Actor& argActor) const;

        // Logs argActor's alias entries and their packages, and the packages CHIM expects.
        void logEntries(RE::Actor& argActor) const;

        // True when argMarker holds alias 1 with no package, and no other alias.
        bool holdsMarkerAlias(RE::TESObjectREFR& argMarker) const;

        // True when alias 1 on argTarget has no package. Other quests' aliases on that actor may stay.
        bool holdsTargetAlias(RE::TESObjectREFR& argTarget) const;

        // Creates a reference of argBase where argActor stands and records it as CHIM's own point, so
        // release() deletes it even when a later check fails. nullptr when it was not created as asked.
        RE::TESObjectREFR* placePoint(RE::Actor& argActor, RE::TESBoundObject* argBase, const char* argWhat);

        // Fills alias 1 with argPoint, checks the fill and turns argMode on for argActor.
        bool fillPoint(RE::Actor& argActor, RE::TESObjectREFR& argPoint, Mode argMode, const char* argWhat);

        // True when the selected, current or run-once package of argActor is one of CHIM's.
        bool runsOwnPackage(RE::Actor& argActor) const;

        Fill fill = nullptr;
        Clear clear = nullptr;
        RE::TESQuest* quest = nullptr;
        RE::BGSRefAlias* actorAlias = nullptr;
        RE::BGSRefAlias* markerAlias = nullptr;
        RE::TESPackage* followPackage = nullptr;
        RE::TESPackage* waitPackage = nullptr;
        // nullptr when the selected set has no Sit package; Sit is then never offered or carried out.
        RE::TESPackage* sitPackage = nullptr;
        // nullptr when the selected set has no follow-actor package. Targeted follow of another actor
        // is then refused; Player following and waiting remain available.
        RE::TESPackage* followActorPackage = nullptr;
        // Found by qualify() before the other checks, so disableMode() works on an unqualified runtime.
        RE::TESGlobal* mode = nullptr;
        RE::TESBoundObject* markerBase = nullptr;
        RE::TESBoundObject* groundSeatBase = nullptr;
        // Set once by qualify() from the selected quest's priority (at least 100), only read afterwards.
        bool teammatePriority = false;
        bool startRequested = false;
        std::uint32_t slotNumber = 0;

        // The ledger of the current world. Each entry stays until its removal was confirmed.
        Owned boundActor;
        Owned releasedActor;
        Owned createdMarker;
        RE::ObjectRefHandle followTarget;
        // Set by onWorldReplaced() until the saved aliases are empty.
        bool scrub = false;
    };
}
