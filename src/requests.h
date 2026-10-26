// Request and dialogue-turn handling: plain-value types copied out of the game, the
// interfaces the plugin implements for game-thread work, and RequestHandler, which turns
// server notifications into fetches, captures, presentations, action claims and result posts.

#pragma once

#include "features/chat/NarrationDisplay.h"

#include "context.h"
#include "features/actions/ActionProtocol.h"
#include "transport.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace chim {
    class VoiceOutputHold;
    // A form copied out of the game as plain values. id is the runtime form ID.
    struct FormRef {
        std::uint32_t              id = 0;
        std::optional<std::string> name;  // empty game names are reported as null
    };

    // Observation of the player's position at capture time. Plain copied
    // values only; no game pointer ever leaves the game thread.
    struct PlayerLocation {
        FormRef                cell;
        bool                   interior = false;
        std::optional<FormRef> worldspace;
        std::optional<FormRef> location;
        float                  x = 0.0f;
        float                  y = 0.0f;
        float                  z = 0.0f;
        std::uint32_t          loadGeneration = 0;
    };

    // Result of one player-location capture.
    struct CaptureOutcome {
        std::string    errorCode;  // empty when location is valid; otherwise a server-allowlisted code
        std::string    errorMessage;
        PlayerLocation location;
    };

    // Local load state copied as plain values. A capture is valid only while
    // the game still has exactly this context.
    struct LoadContext {
        std::uint32_t generation = 0;
        bool          loaded = false;
    };

    // Supplies game.player_location answers. Called on the request worker
    // only. loadContext() reads atomics only and never touches the engine.
    // capture() must fail with LOAD_CHANGED unless the game still has
    // argContext when the game-thread read runs, and return within roughly argWait.
    class LocationSource {
    public:
        virtual ~LocationSource() = default;
        // The current load state, read from atomics only.
        virtual LoadContext    loadContext() = 0;
        // Reads the player's location on the game thread; LOAD_CHANGED if the load state moved.
        virtual CaptureOutcome capture(const LoadContext& argContext, std::chrono::milliseconds argWait) = 0;
    };

    // The origin fences of one dialogue turn, copied from the notification
    // and checked against the fetched turn, the local context and, on the
    // game thread, again before capture and before presentation.
    struct TurnFences {
        std::string   turnId;
        std::string   instanceId;
        std::uint64_t contextRevision = 0;
        std::uint64_t turnRevision = 0;
    };

    // Stable provenance of a placed reference: the defining plugin's file
    // name and the plugin-local form ID (24 bits, or 12 for light plugins).
    struct ReferenceProvenance {
        std::string   plugin;
        std::uint32_t localFormId = 0;
    };

    // Server-owned nonphysical identity, independent of names and every placed-reference field.
    struct NarratorTarget {
        std::string id;
        std::uint64_t revision = 0;
        // Exact immutable identity and its control token must agree; display names never participate.
        bool operator==(const NarratorTarget& other) const { return id == other.id && revision == other.revision; }
    };
    bool validNarratorId(std::string_view argId);

    // A voice type editor ID the snapshot may carry: 1-128 ASCII letters,
    // digits or underscores.
    bool validVoiceType(std::string_view argEditorId);

    // A descriptive player observation, not stable identity or permission to act.
    // No engine handle or pointer leaves the game-thread capture.
    struct CrosshairTarget {
        std::uint32_t              rid = 0;
        std::optional<std::string> name;
        std::string                formType;
    };

    // Game-thread snapshot of one targeted NPC, the player and the location.
    struct DialogueSnapshot {
        std::uint32_t              rid = 0;
        ReferenceProvenance        provenance;
        std::optional<std::string> name;
        std::optional<std::string> race;
        std::optional<std::string> sex;  // "male" / "female"
        // The base NPC's voice type editor ID; omitted from the snapshot when
        // unavailable or not validVoiceType().
        std::optional<std::string> voiceType;
        float                      distance = 0.0f;
        std::optional<std::string> playerName;
        FormRef                    cell;
        bool                       interior = false;
        std::optional<FormRef>     location;
        std::optional<CrosshairTarget> crosshairTarget;
    };

    // Result of one dialogue-target capture.
    struct SnapshotOutcome {
        std::string      errorCode;  // empty when snapshot is valid; otherwise a server-allowlisted code
        std::string      errorMessage;
        DialogueSnapshot snapshot;
    };

    // Result of one reply presentation.
    struct PresentOutcome {
        bool        presented = false;
        bool        unknown = false;  // the game thread started but did not finish in time; nothing is reported
        std::string reason;           // allowlisted not_presented reason when !presented && !unknown
    };

    // Supplies dialogue captures and the final presentation. Called on the
    // request worker only; every game read and the presentation itself run in
    // one SKSE task that re-checks the fences first.
    class DialogueSource {
    public:
        virtual ~DialogueSource() = default;
        // Actor-free text presentation is explicitly supported by an adapter; never falls back to a RID or HUD.
        virtual PresentOutcome presentNarratorTurn(const TurnFences&, const NarratorTarget&, const std::string&, const std::string&,
            std::chrono::steady_clock::time_point, std::chrono::milliseconds) {
            return {false, false, "INTERNAL_ERROR"};
        }
        // Reads the target NPC, player and location snapshot on the game thread after re-checking the fences.
        virtual SnapshotOutcome captureTurn(const TurnFences& argFences, std::uint32_t argRid, std::chrono::milliseconds argWait) = 0;
        // Shows the reply text once on the game thread if the fences and target still match.
        virtual PresentOutcome  presentTurn(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
             const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
             std::chrono::milliseconds argWait) = 0;
        // A reply that will also be spoken: the same checks and one-time
        // presentation, but the turn stays current as the voice turn (see
        // GameContext::claimVoicedPresentation) until its playback ends.
        virtual PresentOutcome presentVoicedTurn(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
            const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
            std::chrono::milliseconds argWait) {
            return presentTurn(argFences, argRid, argExpected, argSpeaker, argText, argLocalDeadline, argWait);
        }
        // Explicit tagged display support; adapters must opt in and preserve the existing receipt meaning.
        virtual PresentOutcome presentNarrationTurn(const TurnFences&, std::uint32_t, const ReferenceProvenance&,
            const std::string&, const std::string&, const std::vector<DisplaySegment>&, bool,
            std::chrono::steady_clock::time_point, std::chrono::milliseconds) {
            return { false, false, "INTERNAL_ERROR" };
        }
        // Subsequent progressive line. Adapters must explicitly support a retained voice claim.
        virtual PresentOutcome presentSegment(const TurnFences&, std::uint32_t, const ReferenceProvenance&,
            const std::string&, const std::string&, std::chrono::steady_clock::time_point, std::chrono::milliseconds) {
            return { false, false, "INTERNAL_ERROR" };
        }
        // Cumulative paired role display under one retained voice claim; unsupported adapters never use plain text.
        virtual PresentOutcome presentProgressiveNarration(const TurnFences&, std::uint32_t, const ReferenceProvenance&,
            const std::string&, const std::string&, const std::vector<DisplaySegment>&, bool,
            std::chrono::steady_clock::time_point, std::chrono::milliseconds) {
            return { false, false, "INTERNAL_ERROR" };
        }
    };

    class VoicePlayer;
    class VoiceTicket;
    struct VoiceJob;
    class ActionSource;

    // Request IDs are 1-64 characters of A-Z a-z 0-9 _ - (the server's pattern).
    bool validRequestId(std::string_view argId);

    // chim_probe only: "ws://host[:port][/prefix]/ws" -> "http://host[:port][/prefix]"; another path gives
    // "http://host[:port]". Empty unless it is a valid plain ws:// URL (see core/ServerUrl.h).
    std::string apiBaseFromWsUrl(std::string_view argWsUrl);

    // Validates an explicit "http://host[:port][/prefix]" (optional trailing "/"), returned without the slash;
    // empty if invalid. Only plain HTTP is built, so https:// is refused here.
    std::string validateApiBase(std::string_view argApiUrl);

    // Handles server notifications. The receive thread calls onConnection()
    // and onNotification(), which only parse, update local fences and queue
    // work, so WebSocket receipt and control messages (cancellation, newer
    // turns) are never delayed by HTTP or game-thread waits. One request worker
    // thread runs the queued HTTP fetches, captures, presentations and posts.
    // Only the configured API base is ever contacted. Action work never takes a
    // query or dialogue queue slot: at most one action.ready and one registration
    // wait at a time, and the worker always takes query and dialogue work first.
    class RequestHandler {
    public:
        // Stores the settings and game interfaces; nothing runs until start().
        RequestHandler(std::string argApiBase, Log& argLog, LocationSource& argLocation, GameContext& argContext, DialogueSource& argDialogue);
        // Stops and joins the worker.
        ~RequestHandler();

        RequestHandler(const RequestHandler&) = delete;
        RequestHandler& operator=(const RequestHandler&) = delete;

        // Optional, before start(): voiced replies are dispatched to it after
        // presentation. Without it every reply is handled as text only.
        void setVoice(VoicePlayer* argVoice) { memberVoice = argVoice; }

        // Optional, before start() and before notifications arrive: the game adapter that
        // supplies action capabilities and bindings and runs claimed actions. Without it
        // action.ready is refused at once and nothing is registered, claimed or reported.
        // The adapter must outlive stop().
        void setActions(ActionSource* argActions) { memberActions = argActions; }

        // Starts the request worker; false, with a log line, when the thread cannot be created.
        bool start();
        // Bounded by the work item in progress. Not under the loader lock.
        void stop();

        // Receive thread: a connection's welcome client_id, or empty when it closed.
        void onConnection(const std::string& argClientId);
        // Receive thread: the "data" object of a notification frame, as JSON text.
        void onNotification(const std::string& argDataJson, const std::string& argClientId);
        // Context publisher thread (ContextPublisher::setPublishedListener): the server accepted
        // this ready context. With an action adapter it queues the context's one registration;
        // without one it does nothing. Never waits.
        void onContextPublished(const ContextSnapshot& argContext);

    private:
        enum class WorkKind {
            REQUEST,
            TURN_CAPTURE,
            TURN_REPLY,
            TURN_SEGMENTS,
            ACTION_READY,
            ACTION_REGISTER
        };

        struct WorkItem {
            WorkKind        kind = WorkKind::REQUEST;
            std::string     id;
            std::string     clientId;
            LoadContext     load;
            TurnFences      fences;
            ActionReady     action;   // ACTION_READY only
            ContextSnapshot context;  // ACTION_REGISTER only: the context the server accepted
        };

        // The exact context an action registration was accepted for, and the bindings the
        // server confirmed for it (empty for an attempt that was not accepted).
        struct RegisteredContext {
            std::string                    clientId;
            std::uint64_t                  revision = 0;
            std::uint32_t                  loadGeneration = 0;
            std::vector<RegisteredBinding> bindings;
        };

        struct PostOutcome {
            bool        acknowledged = false;
            int         httpStatus = 0;
        };

        // Worker-owned, bounded to one live turn and eight immutable line descriptions.
        struct ProgressiveTurn {
            std::shared_ptr<VoiceOutputHold> outputHold; // retains inhibition through inter-line and pre-first-line gaps
            WorkItem item;
            std::vector<std::string> lines;
            std::shared_ptr<VoiceTicket> ticket;
            std::shared_ptr<VoiceJob> lastJob; // retained before presentation, including a throwing/unknown dispatch
            std::size_t completed = 0;
            bool presented = false;
            std::uint32_t loadGeneration = 0;
            std::string target;
            std::string format; // Frozen on the first accepted list, even before its first audio is published.
            std::optional<ProgressiveNarrationView> roles;
            std::chrono::steady_clock::time_point deadline;
        };
        // Starts following an explicitly segmented turn once; repeated hints cannot restart it.
        void beginSegments(const WorkItem& argItem);
        // One bounded poll. Playback and receipts run on the separate voice worker.
        void pollSegments();
        // Worker-loop poll boundary: a throw ends the sequence and logs segments_error with its turn ID.
        void pollSegmentsOrEnd();
        // Releases local output; an already-confirmed final failure needs no second server cancellation.
        void endSegments(bool argSpoken, const std::string& argReason, bool argCancelServer = true);

        enum class Presentation {
            PRESENTED,
            NOT_PRESENTED,
            UNKNOWN  // started on the game thread but not known to have finished; never reported
        };

        // One local presentation outcome, recorded before it is reported.
        struct LedgerEntry {
            TurnFences   fences;
            Presentation outcome = Presentation::UNKNOWN;
            std::string  reason;
        };

        // Queues work for the worker; a full queue or a busy action slot drops it with a log line.
        void enqueue(WorkItem argItem);
        // Worker loop: runs queued items one at a time until stopped.
        void run();
        // Worker thread, after run() ended with an exception: closes enqueue() and
        // drops the queued items with a log line each; nothing is fetched or posted.
        void abandonAfterAbort() noexcept;
        // Sends one work item to the handler for its kind.
        void process(const WorkItem& argItem);

        // True when the key is in the bounded recent-ID cache.
        bool seen(const std::string& argKey) const;
        // Adds a key to the recent-ID cache, evicting the oldest.
        void remember(const std::string& argKey);

        // Fetches a stored request and answers it when it is a valid query for this client.
        void handleRequest(const std::string& argRequestId, const std::string& argClientId, const LoadContext& argContext);
        // Captures the player location and posts the result before the local deadline.
        void answerLocationQuery(const std::string& argRequestId, const std::string& argClientId, const LoadContext& argContext,
            std::chrono::steady_clock::time_point argLocalDeadline);
        // Capture phase of a dialogue turn: fetch, validate, capture and post the snapshot.
        void handleTurnCapture(const WorkItem& argItem);
        // Reply phase: fetch and validate the reply, present it once, then record and report the outcome.
        void handleTurnReply(const WorkItem& argItem);
        // Posts a presented or not_presented outcome with bounded retries.
        bool reportPresentation(const TurnFences& argFences, bool argPresented, const std::string& argReason);
        // Records the outcome in the ledger, then reports it (UNKNOWN is only recorded).
        bool finishReply(const TurnFences& argFences, Presentation argOutcome, const std::string& argReason);
        // Clears the ledger after a context revision change.
        void ledgerSync();
        // The ledger entry for a turn ID, or nullptr.
        const LedgerEntry* ledgerFind(const std::string& argTurnId) const;

        // Approves captured physical actors on the existing worker; no cached approval survives a context change.
        std::optional<std::vector<std::string>> approveActors(const ContextSnapshot& argContext, const std::string& argActors,
            const std::string& argRequestId, std::chrono::steady_clock::time_point argDeadline);

        // Registers the adapter's capabilities and bindings once for an accepted context,
        // trying a timed-out capture or a failed post once more while the context is current.
        void registerActions(const ContextSnapshot& argContext);
        // Claims one notified action exactly once and runs it only on a valid claim.
        void handleActionReady(const ActionReady& argReady);
        // Runs a claimed action unless the context moved or its start deadline passed, then
        // reports a known outcome once.
        void runClaimedAction(const ActionClaim& argClaim, const ContextSnapshot& argClaimedIn,
            std::chrono::steady_clock::time_point argStartDeadline, std::chrono::steady_clock::time_point argResultDeadline);
        // Posts one result body once, never retried, if the client and load are unchanged and
        // it can arrive before argResultDeadline.
        void reportActionResult(const ActionClaim& argClaim, const ActionOutcome& argOutcome, std::chrono::steady_clock::time_point argResultDeadline);

        // Posts the same serialized body at most 3 times (transport error or
        // 502/503/504) within argDeadline. Logs <argEvent>_posted, _ack_mismatch,
        // _refused, _post_failed and _unacknowledged with argSummary. argEchoesTurn
        // reads an acknowledgement that echoes the whole turn up to MAX_TURN_RESPONSE_BYTES;
        // a larger one logs _response_too_large and is never retried.
        template <class AckCheck>
        PostOutcome postWithRetry(const std::string& argPath, const std::string& argSerialized, std::chrono::steady_clock::time_point argDeadline,
            const std::string& argEvent, const std::string& argSummary, AckCheck argAcknowledges, bool argEchoesTurn = false);

        std::string             memberApiBase;
        Log&                    memberLog;
        LocationSource&         memberLocation;
        GameContext&            memberContext;
        DialogueSource&         memberDialogue;
        VoicePlayer*            memberVoice = nullptr;
        std::optional<ProgressiveTurn> memberProgressive; // request worker only
        std::uint64_t memberSegmentFloor = 0; // never restart an attempted sequence
        std::chrono::steady_clock::time_point memberNextSegmentPoll{};
        std::deque<std::string> memberRecent;  // worker only: at most 64 keys, oldest evicted first; process-lifetime only
        // Worker only. Presentation outcomes of the current context revision,
        // at most LEDGER_ENTRIES, oldest evicted first. A context change clears
        // it (every older reply is fenced and can no longer be presented). Any
        // dropped entry raises memberLedgerFloor to its turn revision; a reply at or
        // below the floor that is not in the ledger has an unknown outcome and
        // is neither presented nor reported.
        std::deque<LedgerEntry> memberLedger;
        std::uint64_t           memberLedgerContext = 0;
        std::uint64_t           memberLedgerFloor = 0;

        ActionSource*           memberActions = nullptr;  // set before start(); null means actions are off
        ActionLedger            memberActionLedger;       // worker only
        RegisteredContext       memberRegisterAttempt;    // worker only: the last context a registration was tried for
        RegisteredContext       memberRegistered;         // worker only: the last context the server registered
        bool                    memberHasRegistration = false;
        // Replaced by start() before the worker runs and set by stop() or an abort, so an
        // adapter's game-thread task can see the stop even after the worker has gone.
        std::shared_ptr<std::atomic<bool>> memberActionStop = std::make_shared<std::atomic<bool>>(false);

        std::mutex              memberQueueMutex;
        std::condition_variable memberQueueCv;
        // At most 8 query and dialogue items plus one action.ready and one registration; full
        // lanes drop new work with a log line (a newer registration replaces the queued one).
        std::deque<WorkItem>    memberQueue;
        std::atomic<bool>       memberStopping{ false };
        std::thread             memberWorker;
    };
}
