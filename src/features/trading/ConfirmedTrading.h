// Confirmed trading: the player buys one unit of one item from the NPC answering a typed or spoken
// line, for the price that NPC named. A request offers trading only while that NPC may trade now
// (confirmed_trading: 1). The server may return one offer on the reply, or, when that line also offers
// two-step actions (confirmed_trading_two_step: 1), on the later dialogue.action message. The offer is
// bound to that exact line (chain_id), session, NPC and character, taken at most once, and turned on
// the player update into a question that names the NPC, the item, the count, the price and the
// player's gold: the CHIM Buy/Cancel dialog (ui/ConfirmationView) when it can own the screen, else the
// game's Yes/Cancel box, never both. Only Buy or Yes moves anything, through TradeTransfer. One offer
// exists at a time; nothing of it is saved, and a purchase leaves nothing behind in the world to clean up.

#pragma once

#include "core/LoadEpoch.h"
#include "features/trading/TradeTransfer.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace chim {
    struct SpeechLine;

    // The offer a reply carried, already matched to the request's offer; see ConfirmedTrading::takeReplyOffer().
    struct TradeCommand {
        LoadSession session;
        RE::ObjectRefHandle actor;
        RE::FormID formId = 0;
        std::string npcName;
        std::string chainId;
        std::string requestId;
        std::string itemName;
        std::int32_t price = 0;
        std::int64_t characterId = 0;
        // When the offer stops waiting for an answer, counted from the player's line.
        std::chrono::steady_clock::time_point expires;
        // The cancellation count when it was taken; any later cancellation drops it.
        std::uint64_t fence = 0;
    };

    // Offers, takes and confirms purchases, and moves the item and gold after Yes.
    class ConfirmedTrading {
    public:
        // The dialogue.request flag and the dialogue.result field.
        static constexpr auto CAPABILITY = "confirmed_trading";
        // Sent next to CAPABILITY only when this line also offers two-step actions. The sale may then
        // arrive on dialogue.action instead of on the reply's first line.
        static constexpr auto TWO_STEP_CAPABILITY = "confirmed_trading_two_step";
        static constexpr auto RESULT_FIELD = "trade_offer";
        // How long an offer may wait, from the player's line until the box is shown.
        static constexpr auto OFFER_LIFETIME = std::chrono::minutes(2);
        // How long the player has to answer once the box is shown.
        static constexpr auto CONFIRM_LIFETIME = std::chrono::seconds(60);
        static constexpr std::int32_t ITEM_COUNT = TradeTransfer::ITEM_COUNT;
        static constexpr std::int32_t MAX_PRICE = 100000;
        static constexpr std::size_t MAX_NAME_BYTES = 160;

        // The one ConfirmedTrading of the plugin.
        static ConfirmedTrading& get();

        // kDataLoaded (game thread): trading needs Skyrim 1.6.1170, where the box and the transfer were
        // qualified, the game's message box factory and the gold form. Returns true when it can work;
        // it is offered only after enable(), once the player update hook is installed.
        bool install();

        // kDataLoaded, after the player update hook was installed: trading may be offered from now on.
        void enable() { available = installed; }

        // Game thread, for each typed or spoken line to argListener. Replaces any earlier offer, drops a
        // two-step sale still waiting on its reply, and withdraws a purchase not yet confirmed. Reads no
        // inventory. Returns true when the request may carry CAPABILITY.
        bool offer(RE::Actor& argListener, const LoadSession& argSession, const std::string& argChainId);

        // The request of argChainId was not queued, so no reply can bring its offer.
        void withdrawOffer(const std::string& argChainId);

        // API worker: takes the offer of an NPC reply when it matches the open offer exactly, and closes
        // that offer. Nothing when the reply has no offer, or it does not match. Never throws on a
        // malformed field; a field of the wrong JSON type refuses the offer.
        std::optional<TradeCommand> takeReplyOffer(const nlohmann::json& argResult, const SpeechLine& argLine, const std::string& argSessionId);

        // API worker: takes the offer of a dialogue.action message. The same binding and sale checks as
        // takeReplyOffer(), without a speech line and without the first-segment rule; the message's
        // owner and character stand in for the line's speaker. The purchase is queued only when this
        // reply was already accepted for playback. Otherwise it waits for noteReplyPlayback().
        void takeActionOffer(const nlohmann::json& argResult, const std::string& argChainId, const std::string& argRequestId,
            const std::string& argSessionId);

        // API worker: the reply a direct sale would have ridden on (the NPC's first segment, not a
        // Rechat follow-up) was offered to the speaker. argAccepted is that offer's result. Joins a
        // two-step sale already taken for this reply, or remembers the outcome until the action arrives.
        // A missed, cancelled or stale reply never starts a purchase.
        void noteReplyPlayback(const std::string& argChainId, const std::string& argRequestId, const std::string& argSessionId,
            RE::FormID argSpeakerId, std::int64_t argCharacterId, bool argAccepted);

        // API worker: hands a taken offer to the game thread, once its reply line was accepted for playback.
        void queue(TradeCommand argCommand);

        // Any thread: Cancel reply, push-to-talk, a new line of any kind, a load or a disconnect drops the
        // open offer and a taken one, and withdraws the purchase waiting for an answer. A purchase whose
        // transfer already started is not interrupted.
        void cancelPending(const char* argReason);

        // Socket thread: the server link dropped.
        void onDisconnected() { cancelPending("disconnect"); }

        // Any thread, kPreLoadGame and kNewGame.
        void onGameEnding() { cancelPending("load"); }

        // Game thread, after each player update: prepares a taken offer, shows its box once nothing
        // blocks it, carries out the answer and expires what waited too long. Idle cost: atomic reads.
        void onPlayerUpdate(RE::PlayerCharacter& argPlayer);

        // Any thread, from the box: queues the answer as plain data for the next player update.
        void queueAnswer(std::uint64_t argToken, std::uint64_t argBoxEpoch, std::int32_t argAnswer);

    private:
        using Clock = std::chrono::steady_clock;

        // A request that may bring an offer back.
        struct Offer {
            std::string chainId;
            LoadSession session;
            RE::ObjectRefHandle actor;
            RE::FormID formId = 0;
            std::string npcName;
            std::string rid;
            std::int64_t characterId = 0;
            Clock::time_point expires;
        };

        // A box answer, as the box gave it.
        struct Answer {
            std::uint64_t token = 0;
            std::uint64_t boxEpoch = 0;
            std::int32_t value = -1;
        };

        // The one purchase waiting for the player; game thread only. The item, its name, the count and
        // the price are fixed here and never chosen again.
        struct Proposal {
            TradeCommand command;
            RE::FormID itemId = 0;
            std::uint64_t token = 0;
            bool shown = false;
            bool chatNoticeSent = false;
            Clock::time_point confirmBy;
            // The four stacks the box described; Yes requires them unchanged.
            TradeStacks before;
            // True when the CHIM dialog asks instead of the game's box. That dialog can be closed, so
            // a withdrawn purchase leaves no stale box behind.
            bool inDialog = false;
        };

        // A box still on screen whose purchase was withdrawn or expired; its answer only gets a notice.
        struct StaleBox {
            std::uint64_t token = 0;
            std::string notice;
        };

        // The first segment of the NPC reply a sale belongs to, as SpeakerManager accepted or refused it.
        // The action message may arrive while that reply is still in the ordered fetch queue.
        struct ReplyPlayback {
            std::string chainId;
            std::string requestId;
            std::string sessionId;
            RE::FormID speakerId = 0;
            std::uint64_t fence = 0;
            bool accepted = false;
        };

        // Takes the open offer when argResult carries one for argChainId. argRequireSegment is the direct
        // reply's first-segment and speaker checks; without it, the action's owner and character are checked
        // instead. The offer is closed either way once it names this chain. Nothing when the field is absent.
        std::optional<TradeCommand> takeBoundOffer(const nlohmann::json& argResult, const std::string& argChainId,
            const std::string& argRequestId, RE::FormID argSpeakerId, const std::string& argSessionId, bool argRequireSegment);

        // Caller holds mutex. Queues nothing itself: returns the offer when the latched reply is this one
        // and was accepted, keeps it when that reply has not been seen yet, and drops a missed, cancelled
        // or stale one.
        std::optional<TradeCommand> joinPlayback(TradeCommand argCommand);

        // Turns a taken offer into a proposal: finds the one named item in the NPC's inventory and
        // checks the purchase may start. A refusal is told to the player; no box is shown.
        void prepare(const TradeCommand& argCommand, RE::PlayerCharacter& argPlayer);

        // Shows the box of the waiting proposal once nothing blocks it, or withdraws or expires it.
        void present(RE::PlayerCharacter& argPlayer);

        // Carries out one box answer. The proposal is taken before any engine call, so a repeated or
        // late answer finds nothing and can never move anything twice.
        void answer(const Answer& argAnswer, RE::PlayerCharacter& argPlayer);

        // Drops the waiting proposal; a box already on screen keeps argNotice for its answer, while a
        // CHIM dialog is closed and argNotice shown at once.
        void dropProposal(const char* argReason, const std::string& argNotice);

        // The participants and item of argCommand, resolved again, while both actors may still trade:
        // loaded, alive, out of combat, within reach, in the same session and with the same forms.
        std::optional<TradeParties> resolveParties(const TradeCommand& argCommand, RE::FormID argItemId, RE::PlayerCharacter& argPlayer) const;

        // Shows argText on the HUD and in the chat, from a game task.
        static void notify(const std::string& argText);

        // Queues the game's Yes/Cancel box with argBody for argToken; false when it could not.
        static bool showBox(const std::string& argBody, std::uint64_t argToken, std::uint64_t argBoxEpoch);

        bool installed = false;
        std::atomic_bool available{false};

        // Offer, taken offer and answer, shared by the game thread, the API worker, the socket thread and
        // the box callback. No engine call is made while the mutex is held.
        std::mutex mutex;
        std::optional<Offer> openOffer;
        std::optional<TradeCommand> queued;
        // A two-step sale taken before its reply was accepted for playback.
        std::optional<TradeCommand> awaitingPlayback;
        std::optional<ReplyPlayback> replyPlayback;
        std::optional<Answer> pendingAnswer;
        std::atomic_bool commandQueued{false};
        std::atomic_bool answerQueued{false};
        std::atomic<std::uint64_t> fence{0};

        // Game thread only.
        std::optional<Proposal> proposal;
        std::optional<StaleBox> staleBox;
        std::uint64_t lastToken = 0;
        // Set when a purchase could not be proven complete; trading stays off until the game restarts.
        bool blocked = false;
    };
}
