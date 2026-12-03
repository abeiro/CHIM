// Pick up item: a direct line to a managed NPC may offer pickup_item when that NPC can see at least one
// loose world item within 300 units that nobody else owns. The rows are rid, base_rid, name and distance,
// read from the visible loose-item scan. The dialogue.action names one row of that line's list. The NPC
// does not walk: the game checks the same reference again and calls Actor::PickUpObject once, and the
// receipt says item_picked_up only when the NPC's count of that base rose. Nothing is saved.
// See docs/design/dialogue-actions.md.

#pragma once

#include "core/LoadEpoch.h"
#include "features/dialogue/ActionReceipts.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // Offers the direct-line flag and picks up one captured loose reference.
    class PickupItem {
    public:
        // Health capability and the integer flag on a direct player line.
        static constexpr auto CAPABILITY = "pickup_item";
        // dialogue.action name and the result object. The request flag is the integer 1.
        static constexpr auto ACTION = "pickup_item";
        static constexpr auto RESULT_FIELD = "pickup_item";
        // The loose references this line exposed. The action may name only one row from this array.
        static constexpr auto CANDIDATES = "pickup_item_candidates";
        // Offer radius, in game units, measured from the answering NPC.
        static constexpr float CANDIDATE_RANGE = 300.0f;
        // The reference may drift a little before the pickup runs, but no further than this.
        static constexpr float PICKUP_DISTANCE = 350.0f;
        // How many rows one line may name.
        static constexpr std::size_t MAX_CANDIDATES = 12;

        // The one PickupItem of the plugin.
        static PickupItem& get();

        // Game thread. True when argActor may offer the flag. On success argCandidates is the exposure array.
        bool offer(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection,
            nlohmann::json& argCandidates);

        // Game thread. A direct line moved on. Drops a captured offer that is not this line. A pickup
        // already queued for another line reports superseded when its task runs.
        void noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection);

        // Any thread. The direct line was not queued, so its offer must not accept an action.
        void withdrawOffer(const std::string& argChainId);

        // API worker. A dialogue.action whose result.pickup_item is exactly item_rid and base_rid.
        // argReceipt is set only when that message asked for an outcome report.
        void onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload,
            std::optional<ActionReceipt> argReceipt);

        // Any thread. A load or a new game drops the offer.
        void clear();

    private:
        // One loose reference the line exposed.
        struct Candidate {
            RE::FormID formId = 0;
            std::uint32_t nativeHandle = 0;
            RE::FormID baseId = 0;
            std::string rid;
            std::string baseRid;
            std::string name;
        };

        // The direct line that carried the flag, including the references it exposed.
        struct Offer {
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            std::string npcName;
            RE::FormID actorId = 0;
            std::uint32_t nativeHandle = 0;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            std::vector<Candidate> candidates;
            std::optional<std::int64_t> acceptedMessageId;
        };

        // One accepted action, copied before the game-thread attempt.
        struct Pending {
            std::int64_t messageId = 0;
            LoadSession session;
            std::string chainId;
            std::string npcName;
            RE::FormID actorId = 0;
            std::uint32_t nativeHandle = 0;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            Candidate item;
            std::optional<ActionReceipt> receipt;
        };

        // The actor and character a passing gate names.
        struct Gate {
            std::int64_t characterId = 0;
            std::uint32_t nativeHandle = 0;
        };

        enum class Block : std::uint8_t { Unavailable, Ineligible };

        PickupItem() = default;

        // Game thread. The registered managed character, loaded, alive, awake and not fighting.
        // argBlock says why it failed. argCharacterId 0 accepts the registered character.
        std::optional<Gate> gate(RE::Actor& argActor, const LoadSession& argSession, std::int64_t argCharacterId, Block& argBlock);

        // Game thread. True when argRef is owned by nobody, by argActor, or by the player.
        // The reference's own owner counts first, then the owner of its cell.
        static bool freeToTake(RE::TESObjectREFR& argRef, RE::Actor& argActor);

        // Game thread. Visible loose references that pass every offer filter, nearest first.
        bool collectCandidates(RE::Actor& argActor, std::vector<Candidate>& argCandidates, nlohmann::json& argExposure);

        // Queues the game-thread attempt. Does not touch the reference on the API worker.
        void schedule(Pending argPending);

        // Game thread. Rechecks the line, the NPC and the reference, then one PickUpObject.
        void pickUp(Pending argPending);

        // Posts or drops argPending's receipt once. A load discards the report.
        static void finish(const Pending& argPending, ActionReceipts::Outcome argOutcome, const char* argReason, bool argApplied);

        std::mutex mutex;
        std::string activeChain;
        std::optional<std::uint64_t> activeConnection;
        std::optional<Offer> capturedOffer;
    };
}
