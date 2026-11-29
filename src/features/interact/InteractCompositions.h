// One player Interact composition at a time: list, run, native steps and one receipt.
// InteractView can read the list and the latest observation. The service tells that view when a run
// settles or is dropped. This file does not draw the chooser.
// See docs/design/plugin-actions.md.

#pragma once

#include "core/LoadEpoch.h"
#include "features/interact/InteractRun.h"
#include "net/ApiClient.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace chim {
    // The game-side owner of the current composition run.
    class InteractCompositions {
    public:
        static constexpr auto LIST_PATH = "/api/v1/interact/compositions";
        static constexpr auto RUN_PATH = "/api/v1/interact/runs";
        static constexpr auto RECEIPT_PATH = "/api/v1/interact/receipt";

        struct BeginResult {
            enum class Code : std::uint8_t { Started, Busy, Unavailable, Stale, Rejected, NotOnGameThread };

            Code code = Code::Unavailable;
            const char* detail = nullptr;
            std::string requestId;
        };

        // One finished or in-progress step the later chooser can show.
        struct StepView {
            int index = 0;
            std::string effect;
            std::string outcome;
            std::string reason;
        };

        // The latest run this process has seen. phase is running, settled or dropped.
        struct Observation {
            std::string requestId;
            std::string runId;
            std::string compositionId;
            std::uint64_t revision = 0;
            std::string phase;
            std::vector<StepView> steps;
            std::string narration;
            bool receiptAccepted = false;
        };

        static InteractCompositions& get();

        // Game thread. Drops the open run and any receipt still waiting to be acknowledged.
        void onGameEnding();

        // Any thread. Stops further steps. A receipt for steps already recorded is kept for this load
        // and posted again on a compatible connection until its deadline. The chooser is told once, at the end.
        void onConnectionLost();

        // Fetches the composition list for this handshake generation. argForce asks again.
        // A sealed receipt for this load is reviewed first. The list request itself does not apply an effect.
        void onHandshake(std::uint64_t argGeneration, bool argForce = false);

        // API worker. The health probe queued for this sealed receipt finished. A different generation
        // changes nothing. A failure may arm the next delay. A success the handshake ignored while the
        // API is still down may arm one too. A success it accepted does not. Effects are not applied.
        void onReceiptHealthProbe(std::uint64_t argGeneration, bool argReached);

        // API worker, after the handshake lock is released. The ordinary recovery probe failed and the
        // handshake left pending for offline. A sealed receipt arms its existing wait when this load,
        // the open deadline and the probe cap still allow it. Arming that delay consumes a wake kept
        // from before the seal, so the seal does not arm a second probe after the timer starts the first.
        // A failure that arrives before the game thread seals partial work is kept and applied once when
        // that body is stored. A health wake that is already armed is left as it is. Effects are not applied.
        void onRecoveryProbeFailed();

        // Forgets the cached list. An open run is left for its own binding check.
        void clearOffers();

        // A copy of the cached living compositions for the connection that is current now.
        // Rows stored for an older connection are left out. When this connection offers compositions
        // and no list request for it is outstanding, one refetch is queued after the copy is taken.
        // That request does not start a run, review a receipt, or change connection status.
        std::vector<InteractRun::ListedComposition> listed();

        // Game thread. Captures argActor and the chosen list's effect pairs, then posts one run for argId at argRevision.
        // Refuses when the deadline thread is not running, so a run cannot hold the slot with nobody to release it.
        BeginResult begin(std::string_view argId, std::uint64_t argRevision, RE::Actor* argActor);

        // The latest observation, if a run has been started or dropped since launch.
        std::optional<Observation> observe() const;

        // True while a run has been admitted locally and has not settled or dropped.
        bool busy() const;

    private:
        struct State {
            std::uint64_t gate = 0;
            LoadSession session;
            InteractRun::Binding binding;
            // Effect and value pairs from the list row chosen when this run started.
            std::vector<InteractRun::ListedStep> listedSteps;
            std::string runId;
            // Actor captured when the run started. Resolved again on the game thread before a restore.
            RE::ActorHandle actor;
            std::optional<InteractRun::Sequence> sequence;
            std::string expiresAt;
            // Steady time when the run request was queued. Empty until that post is attempted.
            std::optional<std::chrono::steady_clock::time_point> requestStarted;
            // Steady instant of the server expiry, taken once at admission and capped at the step budget.
            // When requestStarted is set, that budget is measured from it. A later wall-clock sample does not move it.
            // Effects stop one reserve earlier.
            std::optional<std::chrono::steady_clock::time_point> receiptDeadline;
            // Steady cutoff for every step, taken once from the server expiry. It is not moved later.
            std::optional<std::chrono::steady_clock::time_point> executionCutoff;
            int scheduled = -1;
            int claimed = -1;
            bool restoreInFlight = false;
            bool sealAfterRestore = false;
            bool receiptSealed = false;
            bool receiptSending = false;
            std::uint64_t receiptGeneration = 0;
            std::uint64_t receiptSendId = 0;
            int receiptAttempts = 0;
            // Probes already queued for this sealed body. It is not cleared when the connection generation changes.
            int healthRechecks = 0;
            // A pending-to-offline failure arrived before this run was sealed. The seal consumes it once.
            bool missedRecoveryProbe = false;
            // The generation of the health probe in flight for this body. Zero when none is in flight.
            std::uint64_t healthProbeGeneration = 0;
            nlohmann::json receiptBody;
            std::chrono::steady_clock::time_point admissionDeadline{};
        };

        enum class WatchKind : std::uint8_t { None, Admission, Receipt };

        // Starts the one deadline thread. The instance lives until process teardown joins that thread.
        InteractCompositions();

        // Stop wakes the deadline wait, then join returns before the mutex is destroyed.
        ~InteractCompositions() = default;

        // Game thread. Clears a run that still has argStaleGate. The list is cleared only when the connection changed.
        void releaseStale(std::uint64_t argStaleGate, const char* argReason, bool argClearCatalog);

        // Caller holds stateMutex. The handle is released here, so this stays on the game thread.
        // The chooser is notified once.
        void dropLocked(const char* argReason);

        // Caller holds stateMutex. The load and playthrough still name this run. The connection is not checked.
        bool loadStillLocked() const;

        // Caller holds stateMutex. Connection, load and playthrough still name this run.
        bool boundLocked() const;

        // Caller holds stateMutex. Stores the receipt once. A second call keeps the same JSON.
        bool sealLocked();

        // Caller holds stateMutex. Closes unrecorded steps, then seals. Does nothing when the body is already stored.
        bool closePartialLocked(std::chrono::steady_clock::time_point argNow);

        // Queues one send of the sealed body when the load and deadline still allow it.
        void reviewReceipt(bool argCompatible, std::uint64_t argGeneration);

        // Caller holds stateMutex. Replaces the one wait. The timer thread wakes and uses the new deadline.
        void armWatchLocked(WatchKind argKind, std::uint64_t argGate, const std::string& argRequestId, std::chrono::steady_clock::time_point argDeadline);

        // Caller holds stateMutex. Wakes the receipt wait before its deadline, using the next one, two or
        // four second delay. The cap is the probes already queued on this sealed receipt. A second call
        // while that wake is still armed does nothing.
        bool armHealthRecheckLocked();

        // Caller holds stateMutex. The timer thread wakes and finds nothing to expire.
        void clearWatchLocked();

        // Waits until the admission or the sealed receipt deadline. argStop wakes the wait so join can return.
        void runTimer(std::stop_token argStop);

        // Game thread. Releases the action slot once when this wait still names the open run and its deadline has passed.
        void onWatch(WatchKind argKind, std::uint64_t argGate, const std::string& argRequestId);

        // Asks reviewReceipt twice so a queue refusal still gets the one immediate retry.
        // A recovery failure that arrived before the seal arms one health recheck after those reviews.
        void finishSealed();

        // A recovery failure kept before the seal. One call arms at most one health recheck after the body
        // is stored, and only while this connection cannot post that body. A probe already in flight is
        // left alone. The body is not rebuilt.
        void applyMissedRecovery(bool argCompatible);

        // Caller holds stateMutex. Copies recorded steps into the observation.
        void rememberLocked();

        // Game thread. Queues the next unrecorded step, or posts when the sequence is complete.
        void scheduleNext(std::uint64_t argGate, const std::string& argRequestId);

        // Game thread. Runs or skips the one step that is currently next.
        void onStep(std::uint64_t argGate, const std::string& argRequestId);

        // Game thread. Queues the one receipt, then one transport retry is the callback's job.
        void postReceipt(std::uint64_t argGate, const std::string& argRequestId);

        // Worker or game thread. Queues the receipt body that was already checked. False when the queue does not take it.
        // argReceiptDeadline is the steady bound taken at admission. The write is refused once that instant has passed.
        bool sendReceipt(std::uint64_t argGate, const std::string& argRequestId, const LoadSession& argSession, std::uint64_t argConnection,
            std::uint64_t argSendId, std::string argExpiresAt, std::optional<std::chrono::steady_clock::time_point> argReceiptDeadline,
            nlohmann::json argBody);

        // Worker. Keeps a sealed receipt when the answer is lost, or settles on an HTTP status.
        // A down API arms the next health recheck on the receipt wait. The recovered generation resends the sealed body.
        void finishReceipt(std::uint64_t argGate, const std::string& argRequestId, std::uint64_t argConnection, std::uint64_t argSendId,
            const ApiResponse& argResponse);

        // Worker. Reads a run answer and continues on the game thread.
        void onRunAnswer(std::uint64_t argGate, const std::string& argRequestId, const ApiResponse& argResponse);

        // Any thread, and not while the service lock is held. Posts one list GET for argGeneration.
        // A ready list is left in place unless argForce is set. An in-flight request for this generation
        // is left in place unless argForce is set, so a second handshake cannot replace it.
        // argForce starts a newer request and the older answer is ignored. A request that does not report
        // status cannot move the connection generation or arm a health recheck. Effects are not applied.
        void queueCatalog(std::uint64_t argGeneration, bool argForce, bool argReportStatus);

        // Worker. Stores a list answer when it is still the newest request for this handshake.
        void onCatalog(std::uint64_t argGeneration, std::uint64_t argSerial, const ApiResponse& argResponse);

        // Game thread. Installs a parsed run whose effects match the chosen list, then dispatches the first step.
        void admit(std::uint64_t argGate, const std::string& argRequestId, InteractRun::Admission argAdmission);

        // Game thread. The run ended without a receipt.
        void abandon(std::uint64_t argGate, const std::string& argRequestId, const char* argReason);

        // Game thread. Marks the observation settled and releases the handle when this run is still current.
        // A refusal is reported only for argSendId. A proven acceptance does not require that send.
        void noteSettlement(std::uint64_t argSendId, const std::string& argRequestId, bool argAccepted, std::string argNarration);

        mutable std::mutex stateMutex;
        std::condition_variable_any timerCv;
        WatchKind watchKind = WatchKind::None;
        std::uint64_t watchGate = 0;
        std::string watchRequestId;
        std::chrono::steady_clock::time_point watchDeadline{};
        // One earlier wake on the receipt wait. It does not replace the deadline and it is not a frame poll.
        bool healthRecheckArmed = false;
        std::chrono::steady_clock::time_point healthRecheckAt{};
        std::atomic<std::uint64_t> runGate{1};
        std::atomic<std::uint64_t> catalogFetch{0};
        // The newest list request. An older answer must not clear this token or replace the rows.
        std::atomic<std::uint64_t> catalogSerial{0};
        // True while the newest list request has been posted and its answer has not been applied.
        // Read and written with stateMutex.
        bool catalogOutstanding = false;
        bool catalogReady = false;
        std::uint64_t catalogGeneration = 0;
        std::string catalogRevSet;
        std::vector<InteractRun::ListedComposition> catalog;
        bool active = false;
        bool haveObservation = false;
        bool viewNotified = false;
        Observation latest;
        std::optional<State> run;
        // Declared last so it is destroyed before the mutex and the condition variable it waits on.
        std::jthread timer;
    };
}
