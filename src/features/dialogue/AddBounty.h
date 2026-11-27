// Add bounty: a direct line may offer add_bounty when that line captured a known guard bounty,
// including a known zero, for the listener's crime faction. The dialogue.action names that same
// faction and one crime. The nested object is only faction_rid, faction_plugin, crime_type, amount
// and violent. One main-thread attempt calls TESFaction::ModCrimeGold on the faction the guard
// actually has. It does not pay gold, remove stolen items, arrest the player, or clear a bounty.
// Applied is reported only when the selected pool rose by the amount and the other pool did not
// change. A mismatch is not corrected and is not tried again. Nothing is saved.
// See docs/design/dialogue-actions.md.

#pragma once

#include "core/LoadEpoch.h"
#include "features/dialogue/ActionReceipts.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace chim {
    // Offers the direct-line flag and adds one captured jurisdiction's crime gold once.
    class AddBounty {
    public:
        // Health capability and the integer flag on a direct player line.
        static constexpr auto CAPABILITY = "add_bounty";
        // dialogue.action name and the result object. The request flag is the integer 1.
        static constexpr auto ACTION = "add_bounty";
        static constexpr auto RESULT_FIELD = "add_bounty";

        // The one AddBounty of the plugin.
        static AddBounty& get();

        // Game thread: records the actor, player, faction and total this line captured. Returns true
        // only when that guard is still the managed actor of this load and the bounty still matches.
        // A known zero is eligible. An unknown total is not.
        bool offer(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection,
            RE::FormID argFactionId, const std::string& argFactionPlugin, std::int32_t argTotal, std::uint32_t argPlayerHandle);

        // Game thread: a direct line moved on. Drops a captured offer that is not this line.
        // argConnection is set only while this line still carries the flag.
        void noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection);

        // Any thread: the direct line was not queued, so its offer must not accept an action.
        void withdrawOffer(const std::string& argChainId);

        // API worker: a dialogue.action whose result.action is add_bounty and whose result object is
        // exactly the five transported fields for the captured faction. argReceipt is set only when
        // that message asked for an outcome report.
        void onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload,
            std::optional<ActionReceipt> argReceipt);

        // Any thread: a load or a new game drops the offer. An add already handed to the game thread
        // still checks the load before it changes crime gold.
        void clear();

    private:
        // The direct line that carried the flag, including the bounty it captured.
        struct Offer {
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            RE::FormID actorId = 0;
            std::uint32_t nativeHandle = 0;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            RE::FormID playerFormId = 0;
            std::uint32_t playerHandle = 0;
            RE::FormID factionId = 0;
            std::string factionPlugin;
            std::int32_t total = 0;
            std::optional<std::int64_t> acceptedMessageId;
        };

        // One accepted action, copied before the game-thread attempt.
        struct Pending {
            std::int64_t messageId = 0;
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            RE::FormID actorId = 0;
            std::uint32_t nativeHandle = 0;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            RE::FormID playerFormId = 0;
            std::uint32_t playerHandle = 0;
            RE::FormID factionId = 0;
            std::string factionPlugin;
            std::int32_t total = 0;
            std::string crimeType;
            std::int32_t amount = 0;
            bool violent = false;
            std::optional<ActionReceipt> receipt;
        };

        AddBounty() = default;

        // Queues the one recheck and the single ModCrimeGold. A missing task interface does not try again.
        void schedule(Pending argPending);

        // Game thread: rechecks the captured guard, player, jurisdiction and total, then adds once.
        void request(const Pending& argPending);

        std::mutex mutex;
        std::string activeChain;
        std::optional<std::uint64_t> activeConnection;
        std::optional<Offer> capturedOffer;
    };
}
