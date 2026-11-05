// Decides, without touching the game or the network, which save/load message goes to the server
// next and when the loaded game counts as confirmed. SaveState feeds it lifecycle events and
// server answers on the game thread and carries out what it returns. Kept free of game and
// network code so the decisions can be driven by a test program with a fake clock.

#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>

namespace chim {
    // The committed load a dialogue line belongs to: the local epoch it was confirmed in and the fence
    // the server's activation receipt confirmed for it. A plain copy, made on the game thread by
    // SaveSync::confirmedOrigin(); nothing changes it afterwards, so it may travel with queued work.
    struct ConfirmedLoadOrigin {
        std::uint64_t localEpoch = 0;
        std::string   playthroughId;
        std::int64_t  loadGeneration = 0;
        std::string   clientLoadId;

        bool operator==(const ConfirmedLoadOrigin&) const = default;
    };

    // One server answer as SaveSync sees it.
    struct SaveSyncAnswer {
        int            status = 0;
        nlohmann::json body;
        // The request was withdrawn before it was sent.
        bool           withdrawn = false;
    };

    // Save/load control for one process. Not thread safe: SaveState calls it on the game thread only.
    // Only one request is out at a time. Every operation keeps its ID and body for life, so a retry
    // is byte-for-byte the same request, and an operation of a replaced game is never sent again.
    class SaveSync {
    public:
        using Clock = std::chrono::steady_clock;

        static constexpr auto STATE_PATH = "/api/v1/save/state";
        static constexpr auto CREATED_PATH = "/api/v1/save/created";
        static constexpr auto LOADED_PATH = "/api/v1/save/loaded";
        // Ordinary saves waiting for their turn; one more blocks synchronization instead of dropping one.
        static constexpr std::size_t MAX_PENDING_SAVES = 16;
        // Attempts per step, counting the first one. They do not reset when the server reconnects.
        static constexpr int MAX_STATE_ATTEMPTS = 3;
        static constexpr int MAX_POST_ATTEMPTS = 3;
        static constexpr int MAX_RECONCILE_ATTEMPTS = 3;
        // Wait before the second attempt, and before every later one.
        static constexpr auto FIRST_RETRY_DELAY = std::chrono::seconds(2);
        static constexpr auto LATER_RETRY_DELAY = std::chrono::seconds(4);

        enum class Phase { IDLE, AWAIT_STATE, AWAIT_COMMIT, READY, BLOCKED };

        // A request for SaveState to queue. id comes back with its answer.
        struct Request {
            std::uint64_t  id = 0;
            bool           isGet = false;
            std::string    path;
            nlohmann::json body;
            // LoadEpoch the request may be withdrawn with; 0 for read-only checks that must run.
            std::uint64_t  originEpoch = 0;
        };

        // What SaveState must do after one call. readyEpoch is valid when publishReady is set.
        struct Actions {
            std::optional<Request> send;
            bool                   publishReady = false;
            bool                   revokeReady = false;
            // First confirmation of this epoch: register the NPCs of the loaded game once.
            bool                   runContinuation = false;
            std::uint64_t          readyEpoch = 0;
            // Non-empty when the player must be told that saves are no longer synchronized.
            std::string            diagnostic;
        };

        // A new load or new game is about to replace the game: argEpoch is the new local epoch.
        // Readiness ends, waiting saves are dropped, and an operation already out is never resent.
        Actions invalidate(std::uint64_t argEpoch, Clock::time_point argNow);

        // The game of argEpoch is in place: asks the server for its control state, then sends the one
        // activation (save/created starting a load when argNewGame, save/loaded otherwise).
        Actions activate(std::uint64_t argEpoch, bool argNewGame, const std::string& argPlaythroughId, std::int64_t argGamets,
            const std::string& argClientLoadId, Clock::time_point argNow);

        // The game was saved at argGamets in argEpoch: queues an ordinary save for the server.
        Actions addSave(std::uint64_t argEpoch, const std::string& argPlaythroughId, std::int64_t argGamets, Clock::time_point argNow);

        // The answer to request argRequestId.
        Actions onAnswer(std::uint64_t argRequestId, const SaveSyncAnswer& argAnswer, Clock::time_point argNow);

        // Request argRequestId could not be queued; no answer will come.
        Actions onQueueRefused(std::uint64_t argRequestId, Clock::time_point argNow);

        // The answer to request argRequestId can no longer reach the game thread (no task interface
        // or a failed AddTask). The request is settled as unknown: Blocked when it belongs to the
        // current game, otherwise the newest game goes on and reads its record read-only first.
        Actions onAnswerLost(std::uint64_t argRequestId, Clock::time_point argNow);

        // An exception interrupted a decision: gives up the request out, keeps a POST among them as
        // uncertain and blocks until a new load.
        Actions fail(const std::string& argReason);

        // Coarse timer: sends a retry that has become due.
        Actions tick(Clock::time_point argNow);

        // True while a retry waits for its time, so the timer must keep calling tick().
        bool waitsForRetry() const;

        // The confirmed load of argEpoch, copied: only while argEpoch is this epoch, its activation is
        // confirmed and not suspended, the state answer that built or last checked it advertised
        // capabilities.dialogue_origin = 1, and no origin_required refusal withheld it.
        std::optional<ConfirmedLoadOrigin> confirmedOrigin(std::uint64_t argEpoch) const;

        // True when argOrigin is the committed fence of the current epoch and synchronization is not
        // blocked; a superseded epoch or another triple is never matched.
        bool holdsOrigin(const ConfirmedLoadOrigin& argOrigin) const;

        // The server refused a dialogue line of the current load as stale_load: ready ends and the
        // original activation is checked again through the existing activation check. Joins a check or
        // receipt read already pending without resetting its attempts or due time. Does nothing unless
        // the load is confirmed (call holdsOrigin() first).
        Actions recheckActivation(Clock::time_point argNow);

        // The server answered origin_required: no dialogue origin is offered again until a new load.
        void refuseOrigin();

        // Why confirmedOrigin() of a ready epoch is empty: the server refused a line as origin_required,
        // or did not advertise the capability.
        bool originRefused() const { return dialogueOriginRefused; }
        bool originSupported() const { return dialogueOriginSupported; }

        Phase phase() const { return currentPhase; }

    private:
        enum class RequestKind { STATE, POST, RECONCILE, ACTIVATION_CHECK };

        // A load or new game waiting for its activation to be built from a fresh control state.
        struct Intent {
            std::uint64_t epoch = 0;
            bool          newGame = false;
            std::string   playthroughId;
            std::int64_t  gamets = 0;
            std::string   clientLoadId;
            int           stateAttempts = 0;
        };

        // A control state as read from one save.state answer, with that answer's dialogue capability.
        struct ControlRead {
            nlohmann::json control;
            bool           dialogueOrigin = false;
        };

        // One save or load sent to the server. body never changes after it was built.
        struct Operation {
            std::uint64_t  epoch = 0;
            bool           activation = false;
            std::string    operationId;
            std::string    path;
            nlohmann::json body;
            // Answer type: save.restored for save/loaded, save.recorded for save/created.
            std::string    answerType;
            std::string    playthroughId;
            std::string    clientLoadId;
            // capabilities.dialogue_origin of the state answer this activation was built or last read
            // back from.
            bool           dialogueOrigin = false;
            int            postAttempts = 0;
            int            reconcileAttempts = 0;
            // Some attempt reached the wire, so the server may have applied it.
            bool           everSent = false;
            // The last attempt has no trusted answer; its receipt must be read before anything else.
            bool           uncertain = false;
            // A newer game replaced the one this operation belongs to: never sent again.
            bool           superseded = false;
        };

        // The committed load the server follows, as confirmed by the activation receipt.
        struct Fence {
            // The local epoch whose activation committed this fence.
            std::uint64_t epoch = 0;
            std::string   playthroughId;
            std::string   clientLoadId;
            std::int64_t  loadGeneration = 0;
        };

        struct PendingSave {
            std::string  playthroughId;
            std::int64_t gamets = 0;
        };

        struct InFlight {
            std::uint64_t id = 0;
            RequestKind   kind = RequestKind::STATE;
            std::uint64_t epoch = 0;
        };

        // Chooses the next request when nothing is out and no retry is waiting.
        void next(Actions& argActions, Clock::time_point argNow);

        // Builds the activation of argIntent against argControl and makes it the submitted operation.
        void mintActivation(const Intent& argIntent, const ControlRead& argControl);

        // A matching receipt was verified for the submitted, current operation.
        void succeed(const nlohmann::json& argReceipt, Actions& argActions);

        // Stops synchronization: not ready, waiting saves dropped, one diagnostic.
        void block(const std::string& argReason, Actions& argActions);

        // Marks a POST whose answer is unknown as possibly committed.
        void settleUnknown(const InFlight& argRequest);

        // Schedules the next attempt after a failure.
        void delay(int argAttempts, Clock::time_point argNow);

        // Handles the answer of a submitted operation's POST or receipt GET.
        void onPostAnswer(const SaveSyncAnswer& argAnswer, Actions& argActions, Clock::time_point argNow);
        void onReconcileAnswer(const SaveSyncAnswer& argAnswer, Actions& argActions, Clock::time_point argNow);
        void onActivationCheckAnswer(const SaveSyncAnswer& argAnswer, Actions& argActions, Clock::time_point argNow);

        // Schema checks of the server's answers (SaveStateManager at the paired server commit).
        static bool isControl(const nlohmann::json& argControl);
        static bool isStateAnswer(const nlohmann::json& argBody, bool argWithReceipt);
        static bool isReceipt(const nlohmann::json& argReceipt, const std::string& argOperationId, const std::string& argAnswerType);
        // True only for the exact JSON integer 1 at capabilities.dialogue_origin of a state answer.
        static bool hasDialogueOrigin(const nlohmann::json& argBody);

        // Ready is published only for the epoch whose activation was confirmed.
        void publish(Actions& argActions);
        void revoke(Actions& argActions);

        std::uint64_t              epoch = 0;
        Phase                      currentPhase = Phase::IDLE;
        std::optional<Intent>      intent;
        std::optional<Operation>   submitted;
        // Control read by the check of a replaced operation; the newest intent is built from it once.
        std::optional<ControlRead> handoffControl;
        std::optional<Fence>       fence;
        std::string                activationOperationId;
        std::string                activationAnswerType;
        std::int64_t               controlRevision = 0;
        std::int64_t               lastSavedGamets = -1;
        // An ordinary save had no trusted answer: ready stays off until the activation is checked again.
        bool                       suspended = false;
        bool                       checkActivation = false;
        int                        activationCheckAttempts = 0;
        // Capability of the state answer that confirmed or last checked the activation; cleared with the fence.
        bool                       dialogueOriginSupported = false;
        // An origin_required refusal withholds the dialogue origin until a new load.
        bool                       dialogueOriginRefused = false;
        bool                       continuationDone = false;
        std::deque<PendingSave>    pending;
        std::optional<InFlight>    inFlight;
        Clock::time_point          due{};
        std::uint64_t              nextRequestId = 0;
    };
}
