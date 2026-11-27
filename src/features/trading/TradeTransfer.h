// The only code of confirmed trading that reads inventory stack shapes or moves items: it copies the
// four stacks a purchase touches (the item and the gold of the player and of the NPC) into plain
// values, decides whether a purchase may start, and runs it with the game's own item transfer. A
// purchase moves one plain unit of the item from the NPC to the player, then the price in the
// player's plain gold to the NPC, and checks the exact result after each step. Game thread only.

#pragma once

#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // One extra-data list of an inventory stack, copied by value so no engine pointer outlives the read.
    struct TradeExtraList {
        // How the list's leveled-item entry was seen: the presence bit, the typed entry and the type
        // walk all agree it is absent or present, or they disagree.
        enum class Leveled : std::uint8_t { ABSENT, PRESENT, INCONSISTENT };

        std::int32_t               count = 0;
        RE::FormID                 ownerId = 0;
        // Extra-data type ids, sorted.
        std::vector<std::uint32_t> types;
        bool                       leveledBit = false;
        // Set only when the typed lookup returned a leveled-item entry.
        std::optional<RE::FormID>  leveledItemId;

        auto operator<=>(const TradeExtraList&) const = default;

        // Classifies the leveled-item entry; any disagreement is INCONSISTENT and refused.
        Leveled leveled() const;
    };

    // One object's stack in one inventory: the total the game reports and every extra-data list.
    struct TradeStack {
        bool                        readable = false;
        // More lists or types than TradeTransfer reads; such a stack is never used.
        bool                        truncated = false;
        std::int32_t                total = 0;
        std::int64_t                listedCount = 0;
        bool                        questObject = false;
        bool                        worn = false;
        bool                        enchanted = false;
        // Owner the inventory entry reports, 0 for none. Unset when the inventory had no entry for
        // the object, which is not the same as unowned.
        std::optional<RE::FormID>   entryOwnerId;
        // Sorted, so equal stacks compare equal.
        std::vector<TradeExtraList> lists;

        bool operator==(const TradeStack&) const = default;

        // Units that carry no extra data.
        std::int64_t plainCount() const { return std::int64_t{total} - listedCount; }
    };

    // The four stacks a purchase touches, read at one moment.
    struct TradeStacks {
        TradeStack playerItem;
        TradeStack npcItem;
        TradeStack playerGold;
        TradeStack npcGold;

        bool operator==(const TradeStacks&) const = default;
    };

    // The engine objects of one purchase. Valid only inside the game-thread call that resolved them.
    struct TradeParties {
        RE::PlayerCharacter* player = nullptr;
        RE::Actor*           npc = nullptr;
        RE::TESBoundObject*  item = nullptr;
        RE::TESBoundObject*  gold = nullptr;
    };

    // Reads and moves the stacks of one purchase.
    class TradeTransfer {
    public:
        // Gold is read from the inventory by its form; Actor::GetGoldAmount crashes on 1.6.1170.
        static constexpr RE::FormID   GOLD_FORM_ID = 0xF;
        static constexpr std::int32_t ITEM_COUNT = 1;
        // Bounds of what a stack may hold and how much of it is read.
        static constexpr std::int64_t MAX_STACK_TOTAL = 1000000;
        static constexpr std::size_t  MAX_EXTRA_LISTS = 16;
        static constexpr std::size_t  MAX_EXTRA_TYPES = 32;

        // Why a purchase may not start; NONE when it may.
        enum class Refusal : std::uint8_t { NONE, NO_FUNDS, ITEM_NOT_PLAIN, PLAYER_ITEM_NOT_PLAIN, GOLD_NOT_PLAIN, TOO_MUCH };

        // How a purchase ended. Only COMPLETED moved the item and the full price; REFUSED moved nothing
        // because the participants changed first; UNDONE means no gold moved and the item went back
        // exactly; BLOCKED means the result could not be proven safe.
        enum class Result : std::uint8_t { COMPLETED, REFUSED, UNDONE, BLOCKED };

        // The gold form, or null when the loaded data does not hold the expected one.
        static RE::TESBoundObject* goldForm();

        // Game thread. The filtered stack read a purchase uses, for one object in one container.
        static TradeStack captureOne(RE::TESObjectREFR* argOwner, RE::TESBoundObject* argObject);

        // True when argCount plain units can leave argStack. A purchase uses this rule for the item.
        static bool canGivePlain(const TradeStack& argStack, std::int32_t argCount);

        // True when argStack can take argCount new plain units and stay inside the read limit.
        static bool canReceivePlain(const TradeStack& argStack, std::int32_t argCount);

        // True when argAfter is argBefore with only argDelta plain units added or removed.
        static bool plainMoveExact(const TradeStack& argBefore, const TradeStack& argAfter, std::int64_t argDelta);

        // Reads the four stacks of argParties.
        static TradeStacks capture(const TradeParties& argParties);

        // Whether a purchase of one unit for argPrice may start from argStacks.
        static Refusal check(const TradeStacks& argStacks, std::int32_t argPrice);

        // Runs a purchase whose check() passed on argBefore, the stacks the player confirmed.
        // argSameParties must re-resolve the participants and the session and answer true only while
        // they are unchanged and may still trade; it is asked before and after each engine call.
        // UNDONE and BLOCKED must stop every later purchase; REFUSED moved nothing.
        static Result buy(const TradeParties& argParties, const TradeStacks& argBefore, std::int32_t argPrice,
            const std::function<bool()>& argSameParties);

        // Short text of four stacks for the log.
        static std::string describe(const TradeStacks& argStacks);
    };
}
