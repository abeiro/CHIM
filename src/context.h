// Local game context shared by every thread: the game instance ID, the context
// revision that fences server work, the active and voiced dialogue turns, and the
// worker that publishes the context to the server.

#pragma once

#include "transport.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace chim {
    // 32 lowercase hex characters from std::random_device.
    std::string randomHexId();

    // A consistent copy of the local game context.
    struct ContextSnapshot {
        std::string   instanceId;
        std::string   clientId;  // empty while disconnected
        std::uint64_t revision = 0;
        std::uint32_t loadGeneration = 0;
        bool          ready = false;
        std::string   reason;
    };

    // Local state of a dialogue turn's revision within this game instance.
    enum class TurnState {
        ACTIVE,
        SUPERSEDED,  // a newer turn has been seen
        CANCELLED    // cancelled, failed, or never started
    };

    // The DLL's local fences. game_instance_id is random per process. The
    // context revision increases on every load start, load end, new game,
    // main menu, loading screen, player cell change and new connection, so a
    // turn or capture fenced to an older revision is rejected locally at once,
    // before the server has heard about the change. Turn revisions are the
    // server's per-instance turn counter; only the newest started turn is
    // active. All methods are thread-safe and never wait on I/O; the game
    // thread only takes the short internal mutex.
    class GameContext {
    public:
        // Creates the context with a new random game instance ID.
        GameContext();

        // Random per process; never changes.
        [[nodiscard]] const std::string& instanceId() const { return memberInstanceId; }

        // Optional observer called after every revision change, on the thread
        // that made it and with no lock held. It must not block.
        void setChangeListener(void (*argListener)()) { memberListener.store(argListener); }

        // Records a new state and increments the revision (any thread).
        void change(bool argReady, std::uint32_t argLoadGeneration, const char* argReason);

        // Every connection change increments the revision (the server binds
        // contexts to connections). An empty ID marks the connection lost: the
        // active turn is dropped at once and nothing fenced to the old revision
        // can become current again. Game readiness is kept, so the reconnect's
        // new revision is published with the correct state.
        void setConnection(const std::string& argClientId);

        // A consistent copy of every field, taken under the mutex.
        [[nodiscard]] ContextSnapshot snapshot() const;
        // The current context revision, read without the mutex.
        [[nodiscard]] std::uint64_t   revision() const { return memberRevision.load(); }
        // Game readiness only (loaded, no Main Menu or loading screen).
        [[nodiscard]] bool            ready() const { return memberReady.load(); }

        // True when connected, ready and still at exactly this revision.
        [[nodiscard]] bool isCurrent(std::uint64_t argRevision) const {
            return memberConnected.load() && memberReady.load() && memberRevision.load() == argRevision;
        }

        // Starts a turn only if it is newer than every turn seen so far; it
        // becomes the single active turn.
        bool beginTurn(std::uint64_t argTurnRevision, std::uint64_t argExpectedContext = 0);
        // Invalidates the turn (and any older active turn) immediately. With
        // argByPlayer, the same locked step records that the player cancelled this
        // exact turn in the current context revision (one slot, newest turn wins).
        void cancelTurn(std::uint64_t argTurnRevision, bool argByPlayer = false);
        // True only while connected, ready and still at exactly this revision, and
        // the player cancelled exactly this turn in it. A later context change, or a
        // record made in a later context, makes it false.
        [[nodiscard]] bool playerCancelled(std::uint64_t argContextRevision, std::uint64_t argTurnRevision) const;
        // Whether this turn is still active, was superseded by a newer turn or was cancelled.
        [[nodiscard]] TurnState turnState(std::uint64_t argTurnRevision) const;

        enum class Claim {
            CLAIMED,
            CONTEXT_CHANGED,
            SUPERSEDED,
            CANCELLED
        };
        // The local presentation cut-off. Under the same mutex as every
        // invalidation (change, setConnection, beginTurn, cancelTurn), checks
        // that the context is connected, ready and unchanged and the turn is
        // the active turn, and if so clears the active turn so it can be
        // claimed only once. Any invalidation applied before this returns wins;
        // any applied after it cannot stop the claimed submission. Never waits
        // and calls nothing outside this object while holding the mutex.
        [[nodiscard]] Claim claimPresentation(std::uint64_t argContextRevision, std::uint64_t argTurnRevision);

        // Voiced variant: the same one-time cut-off (the active turn is
        // cleared, so the reply is presented at most once), and the turn also
        // becomes the single voice turn, which stays current for its playback
        // until any invalidation (change, setConnection, a newer beginTurn,
        // cancelTurn at or above it) or endVoice().
        [[nodiscard]] Claim claimVoicedPresentation(std::uint64_t argContextRevision, std::uint64_t argTurnRevision, bool argContinuation = false);
        // True while connected, ready, at exactly this revision and the turn is the voice turn.
        [[nodiscard]] bool voiceCurrent(std::uint64_t argContextRevision, std::uint64_t argTurnRevision) const;
        // Clears the voice turn when its playback ends, but only if it is still exactly this turn.
        void               endVoice(std::uint64_t argTurnRevision);

    private:
        const std::string          memberInstanceId;
        mutable std::mutex         memberMutex;
        std::string                memberClientId;
        std::uint32_t              memberLoadGeneration = 0;
        std::string                memberReason = "start";
        bool                       memberConnectedBefore = false;
        std::atomic<std::uint64_t> memberRevision{ 1 };
        std::atomic<bool>          memberReady{ false };
        std::atomic<bool>          memberConnected{ false };
        std::uint64_t              memberHighestTurn = 0;  // guarded by memberMutex
        std::atomic<std::uint64_t> memberActiveTurn{ 0 };
        std::uint64_t              memberVoiceTurn = 0;  // guarded by memberMutex
        std::uint64_t              memberPlayerCancelContext = 0;  // guarded by memberMutex
        std::uint64_t              memberPlayerCancelTurn = 0;     // guarded by memberMutex
        std::atomic<void (*)()>    memberListener{ nullptr };

        // Calls the change listener, if any; callers must not hold memberMutex.
        void notifyChange() const;
        // Bodies of change() and setConnection(); the caller holds memberMutex.
        void changeLocked(bool argReady, std::uint32_t argLoadGeneration, const char* argReason);
        void setConnectionLocked(const std::string& argClientId);
    };

    // Publishes the latest local context to POST {ApiBase}/api/v1/game/context
    // on its own thread, so publishing never waits behind request work and the
    // game thread never waits for HTTP. Only the newest revision is sent
    // (intermediate ones are skipped); the server refuses older revisions.
    class ContextPublisher {
    public:
        // Stores the settings only; start() launches the worker.
        ContextPublisher(std::string argApiBase, Log& argLog, GameContext& argContext);
        // Stops and joins the worker.
        ~ContextPublisher();

        ContextPublisher(const ContextPublisher&) = delete;
        ContextPublisher& operator=(const ContextPublisher&) = delete;

        // Optional, before start(): called on the publisher thread once for each ready context
        // revision the server accepted and echoed back exactly (instance, client, revision,
        // load and state). It must only queue work and never block. Without it nothing extra
        // is read from the acknowledgement.
        void setPublishedListener(std::function<void(const ContextSnapshot&)> argListener) { memberPublishedListener = std::move(argListener); }

        // Starts the publishing worker; false, with a log line, when the thread cannot be created.
        bool start();
        // Bounded by one HTTP exchange (3 s). Not under the loader lock.
        void stop();
        // Optional prompt to publish now instead of at the next poll.
        void wake();

    private:
        // Worker loop that posts each new context revision (see context.cpp).
        void run();
        // Validates the paired server's complete acknowledgement before publication or dependent work.
        bool acknowledge(const ContextSnapshot& argSnapshot, const std::string& argBody, bool& argDuplicate, std::uint64_t& argStaled);
        // Tells the listener only about a still-current accepted ready context; callback failure is not retried.
        void notifyPublished(const ContextSnapshot& argSnapshot);

        std::string             memberApiBase;
        Log&                    memberLog;
        GameContext&            memberContext;
        std::function<void(const ContextSnapshot&)> memberPublishedListener;  // set before start(); read by the worker only
        std::atomic<bool>       memberStopping{ false };
        std::mutex              memberWaitMutex;
        std::condition_variable memberWakeCv;
        bool                    memberWoken = false;
        std::thread             memberWorker;
    };
}
