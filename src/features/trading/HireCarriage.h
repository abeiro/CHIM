// Hire carriage: a direct line may offer hire_carriage when the listener is one safe managed live
// NPC, the stock carriage quest is idle, and this connection's hireCarriageGeneration is current.
// The request then carries hire_carriage 1 and carriage_destinations, the display names still
// available and not the place the player is already standing. The server decides which characters
// are drivers. A dialogue.action is accepted only when result.action is hire_carriage,
// result.carriage_offer is exactly chain_id, owner_rid, character_id, cost_gold and destination,
// and result.closing_message_id is that reply's id beside the offer. The destination must be one
// offered display name, and that name with spaces and apostrophes removed must be the canonical
// name captured with it. The player is asked once, after that closing reply is spoken or after
// 12 seconds when playback failed without an explicit speech stop. Give Gold uses
// ConfirmationView::openPayment; the qualified message box is the fallback. Yes hands the driver,
// marker, fee and session to CarriageTravel, which checks the engine and reports the outcome.
// A new line, director, rechat, cancel, push-to-talk, disconnect or save drops the proposal and
// cancels CarriageTravel, which voids the fare even after departure. Nothing is saved.
// Handles and ids are kept. Live engine pointers are not.

#pragma once

#include "core/LoadEpoch.h"
#include "features/dialogue/ActionReceipts.h"
#include "features/trading/CarriageDestinations.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace chim {
    // Offers one carriage on the direct line and asks the player once before CarriageTravel runs.
    class HireCarriage {
    public:
        // Health capability and the integer flag on a direct player line.
        static constexpr auto CAPABILITY = "hire_carriage";
        // Display names returned for that same request. The server does not edit this list.
        static constexpr auto DESTINATIONS = "carriage_destinations";
        // dialogue.action name. The request flag is the integer 1.
        static constexpr auto ACTION = "hire_carriage";
        // The result object. Exactly chain_id, owner_rid, character_id, cost_gold and destination.
        static constexpr auto RESULT_FIELD = "carriage_offer";
        // The reply message whose playback settles the wait. It sits beside the offer, not inside it.
        static constexpr auto CLOSING_FIELD = "closing_message_id";
        // A spoken reply asks sooner. A failed reply with no speech-stop change waits this long, then asks.
        static constexpr auto SPEECH_WAIT = std::chrono::seconds(12);
        // How long the one question stays up. It is not asked a second time.
        static constexpr auto CONFIRM_LIFETIME = std::chrono::seconds(60);
        // Payment tokens start at 1. Room rental uses its own high range. This range is carriage's.
        static constexpr std::uint64_t UI_TOKEN_BASE = 0x4341525200000000ULL;

        // The one HireCarriage of the plugin.
        static HireCarriage& get();

        // Game thread, for the original direct player line only. A second call for the same chain does
        // not offer again. Returns true only when argActor is still a safe managed live NPC, the stock
        // carriage is idle, argConnection is the current hireCarriageGeneration, and at least one
        // destination from CarriageDestinations::available is not where the player already is.
        // argDestinations then receives those display names in snapshot order.
        bool offer(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection,
            nlohmann::json& argDestinations);

        // Game thread. A direct line moved on. Drops a captured offer, a wait, or a question that is
        // not this line, and cancels CarriageTravel when that trip belonged to the line that moved on.
        // argConnection is set only while this line still carries the flag. Cancel and push-to-talk
        // call this before they stop speech. An empty chain or a null connection drops the open offer.
        void noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection);

        // Any thread. The direct line was not queued, so its offer must not accept an action.
        // A trip already handed off for this chain is cancelled too.
        void withdrawOffer(const std::string& argChainId);

        // API worker. The chain's NPC reply was accepted for playback, or refused before it started.
        // Only an accepted reply becomes the closing reply. A refusal leaves no closing reply.
        void noteReplyQueued(const std::string& argChainId, const std::string& argRequestId, const std::string& argSessionId,
            std::uint64_t argOriginEpoch, RE::FormID argSpeakerId, std::int64_t argMessageId, bool argAccepted);

        // Speaker thread, or the thread that refused the line. argSpoken is true only for a delivered
        // line. A stop-generation change here cancels a waiting question. A failed line without that
        // change stays eligible until the 12 second wait ends.
        void noteReplyPlayback(std::int64_t argMessageId, const std::string& argRequestId, const std::string& argChainId,
            const std::string& argSessionId, std::uint64_t argOriginEpoch, RE::FormID argSpeakerId, bool argSpoken);

        // API worker. A dialogue.action whose result.action is hire_carriage. The offer object has
        // the five fields and no others. closing_message_id must be the bound closing reply.
        // argReceipt is set only when that message asked for an outcome. CarriageTravel reports the
        // trip's outcome through the completion given to dispatch; this method reports only a refusal
        // or a cancellation that happens before dispatch.
        void onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload,
            std::optional<ActionReceipt> argReceipt);

        // Game thread, from the existing player update. Applies a message-box answer, and withdraws
        // a payment dialog the view no longer owns. Returns at once when nothing is open.
        void onPlayerUpdate();

        // Game thread. The payment dialog answered. A stale token changes nothing.
        static void onAnswer(std::uint64_t argToken, std::uint64_t argEpoch, bool argAccepted);

        // Any thread. Stores one message-box answer. The game thread applies it.
        void queueAnswer(std::uint64_t argToken, std::uint64_t argEpoch, bool argAccepted);

        // Any thread. Drops the offer, the wait and the question, and calls CarriageTravel::cancel
        // so a fare is void even after departure. argReason is the receipt and log code.
        void cancel(const char* argReason);

        // Any thread. A load or a new game drops the proposal. A receipt for the ended game is not
        // posted. CarriageTravel::cancel still runs so a departure in that game is not paid.
        void clear();

    private:
        using Clock = std::chrono::steady_clock;

        // One destination captured with the line. The handle is not a live pointer.
        struct Stop {
            std::string name;
            std::string canonical;
            RE::FormID markerId = 0;
            RE::FormID worldspaceId = 0;
            RE::NiPoint3 position{};
            RE::ObjectRefHandle marker;
        };

        // The last NPC reply accepted for the direct line that carries the flag.
        struct Reply {
            std::int64_t messageId = 0;
            std::string requestId;
            std::string sessionId;
            std::uint64_t originEpoch = 0;
            RE::FormID speakerId = 0;
            bool played = false;
            bool spoken = false;
            bool speechStopped = false;
        };

        // The direct line that carried the flag, including every marker it offered.
        struct Offer {
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            std::string npcName;
            RE::FormID actorId = 0;
            std::uint32_t actorHandle = 0;
            RE::FormID actorBaseId = 0;
            RE::ObjectRefHandle driver;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            RE::FormID playerFormId = 0;
            std::uint32_t playerHandle = 0;
            std::uint64_t stopGeneration = 0;
            std::vector<Stop> destinations;
            std::optional<Reply> reply;
            std::optional<std::int64_t> acceptedMessageId;
        };

        // One accepted action, copied before the question is shown.
        struct Pending {
            std::int64_t messageId = 0;
            std::int64_t closingMessageId = 0;
            LoadSession session;
            std::string chainId;
            std::string requestId;
            std::string ownerRid;
            std::string npcName;
            std::string destination;
            std::string canonical;
            RE::FormID actorId = 0;
            std::uint32_t actorHandle = 0;
            RE::FormID actorBaseId = 0;
            RE::ObjectRefHandle driver;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            RE::FormID playerFormId = 0;
            std::uint32_t playerHandle = 0;
            RE::FormID markerId = 0;
            RE::FormID worldspaceId = 0;
            RE::NiPoint3 markerPosition{};
            RE::ObjectRefHandle marker;
            std::int32_t costGold = 0;
            std::uint64_t stopGeneration = 0;
            Clock::time_point deadline;
            std::optional<ActionReceipt> receipt;
        };

        // The one question. settled is set once an answer is being applied.
        struct Prompt {
            Pending pending;
            std::uint64_t uiToken = 0;
            std::uint64_t ticket = 0;
            bool inDialog = false;
            bool shown = false;
            bool settled = false;
            Clock::time_point confirmBy{};
        };

        // One stored answer from the payment dialog or the message box.
        struct Answer {
            std::uint64_t token = 0;
            std::uint64_t epoch = 0;
            bool accepted = false;
        };

        // A trip dispatch has accepted. Cancel still has to reach CarriageTravel.
        struct OpenTrip {
            std::string chainId;
            std::uint64_t connection = 0;
        };

        // What a drop has to finish after the lock is released.
        struct Dropped {
            std::optional<ActionReceipt> receipt;
            const char* reason = "cancelled";
            std::uint64_t closeToken = 0;
            bool shown = false;
            bool voidFare = false;
        };

        HireCarriage() = default;

        // Starts the single waiter. It sleeps until the speech deadline or the question deadline.
        bool ensureWaiter();

        // Waits out the armed deadline, then asks the game thread to show the question or retire it.
        void runWaiter(std::stop_token argStop);

        // Caller holds mutex. Removes the armed speech wait and advances the ticket.
        std::optional<Pending> takeWaitingLocked();

        // Caller holds mutex. argChain null drops every proposal. Otherwise argDropMatch drops only
        // that chain, and a keep drops everything that is not that chain. argRequireConnection also
        // compares the generation. Sets voidFare when CarriageTravel must cancel.
        Dropped dropLocked(const std::optional<std::string>& argChain, std::uint64_t argConnection, bool argRequireConnection,
            bool argDropMatch, const char* argReason);

        // Queues the one recheck and the question. A missing task interface does not try again.
        void schedule(Pending argPending);

        // Game thread. Rechecks the captured line, then opens the one payment question.
        void present(Pending argPending);

        // Game thread. Applies the stored answer, or returns at once when there is none.
        void applyAnswer();

        // Game thread. Speech has finished or been cut. Yes calls CarriageTravel::dispatch once.
        void accept(Prompt argPrompt);

        // Game thread. Closes the payment dialog for argToken when this thread may touch the view.
        static void closeDialog(std::uint64_t argToken);

        // Shows the qualified Yes/Cancel box. False means no box was queued.
        bool showBox(const std::string& argBody, std::uint64_t argToken, std::uint64_t argEpoch);

        std::mutex mutex;
        std::condition_variable_any wake;
        std::once_flag waiterStarted;
        std::uint64_t waitTicket = 0;
        std::uint64_t nextUiToken = UI_TOKEN_BASE;
        std::string activeChain;
        std::optional<std::uint64_t> activeConnection;
        std::optional<Offer> capturedOffer;
        std::optional<Pending> waiting;
        std::optional<Prompt> prompt;
        std::optional<Answer> answer;
        std::optional<OpenTrip> openTrip;
        bool dispatchingFare = false;
        bool cancelAfterDispatch = false;
        std::string dispatchChain;
        std::uint64_t dispatchConnection = 0;
        std::jthread waiter;
    };
}
