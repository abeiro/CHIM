// The world object the player is holding. On SE/AE that is the grab-key hold the engine keeps for the
// player. Skyrim VR has no such hold: an object is held in a hand, and the hand that holds it is read
// through the public mod API of HIGGS, the VR hand-physics mod most VR players use. Without HIGGS a VR
// player holds nothing here. See docs/design/vr.md.

#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // Reads what the player is holding, the same way on every runtime the plugin supports.
    class PlayerGrab {
    public:
        // Plain values only. Two instances of the same base item remain distinct.
        struct Item {
            RE::FormID id;
            RE::FormID base;
            std::string name;
            std::string hand;
        };

        // An absent reading means no hand interface. A present, empty reading means nothing held.
        static std::optional<std::vector<Item>> items();
        static void changed();
        static bool refreshDue();

        // Which hand holds the object. FLAT is the grab key of SE/AE, which has no hand.
        enum class Hand { FLAT, LEFT, RIGHT };

        // One held object and the hand that holds it.
        struct Held {
            RE::NiPointer<RE::TESObjectREFR> ref;
            Hand hand = Hand::FLAT;
        };

        // Main thread, at kPostPostLoad. On Skyrim VR asks HIGGS for its API once and logs whether it
        // answered. Does nothing on SE/AE.
        static void connect();
        // True only after the optional hand API answered.
        static bool connected();

        // Game thread. The object the player holds, or an empty ref. On VR the right hand is read first.
        static Held held();

        // Game thread. The object held with the SE/AE grab key, or an empty ref. Read by the runtime's own offset
        // because the pinned CommonLib predates Skyrim 1.7.99. Polling it never changes the player. On VR this is
        // CommonLib's answer, which is always empty: VR hands are read through held().
        static RE::NiPointer<RE::TESObjectREFR> grabKeyRef();

        // Game thread. Every object the player holds: the grab-key object first on SE/AE (the second is empty),
        // the right then the left hand on VR. Empty refs where nothing is held.
        static std::array<RE::NiPointer<RE::TESObjectREFR>, 2> heldRefs();

        // Game thread. True while the player still holds argRef in a hand or with the grab key.
        static bool holds(const RE::TESObjectREFR* argRef);

        // The hand label for actions, scenes and logs: "flat", "left" or "right".
        static const char* handName(Hand argHand);
    };
}
