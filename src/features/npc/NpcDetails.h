// NPC Details and current-load activation preferences for the master menu: the target captured when the menu opened,
// the request for POST /api/v1/game/character/details, the checked server answer and the
// bounded worker implementation reused by independent detail/activation instances, and the record of
// Custom saves whose server outcome is unknown. No CommonLibSSE or game dependency, so it is
// part of chim_transport and can be checked outside Skyrim.

#pragma once

#include "requests.h"
#include "transport.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace chim {
    // What the menu found under the crosshair when it opened. Only OK can be fetched.
    enum class NpcTargetStatus {
        NONE,         // no person under the crosshair
        NOT_ALLOWED,  // a person that is not loaded or out of reach
        DYNAMIC,      // a reference created at run time (FF), which has no plugin
        UNSUPPORTED,  // a placed reference whose plugin cannot be identified
        OK
    };

    // The immutable target of one menu session, captured on the game thread before the
    // menu takes focus. name is cosmetic and never sent; rid and provenance identify it.
    struct NpcTarget {
        NpcTargetStatus     status = NpcTargetStatus::NONE;
        std::uint32_t       rid = 0;
        ReferenceProvenance provenance;
        std::string         name;
    };

    // The native state of the NPC Details page.
    enum class NpcDetailsState {
        IDLE,         // not requested in this menu session
        LOADING,      // one request is in flight
        READY,        // the server's saved details are shown
        UNAVAILABLE,  // the server refused, answered badly or has no such route
        STALE,        // the game context changed before or during the request
        OFFLINE,      // no server connection, or the request could not reach it
        UNKNOWN       // the server has no character for this exact reference
    };

    // One goal from the saved roleplay profile.
    struct NpcGoal {
        std::string id;
        std::string text;
        std::string status;  // active, completed or abandoned
    };

    // The server's saved details for one character, already checked against the request.
    struct NpcDetails {
        std::uint64_t              characterId = 0;
        std::optional<std::string> displayName;
        std::string                pluginName;   // lower-case, as the server stores it
        std::string                localFormId;  // 6 upper-case hex digits
        std::uint64_t              profileRevision = 0;
        std::string                shortDescription;
        std::string                occupation;
        std::string                race;
        std::string                gender;
        std::string                appearance;
        std::string                personality;
        std::string                speechStyle;
        std::string                background;
        std::vector<NpcGoal>       goals;
        std::string                custom;
        bool                       hasPreset = false;
        std::uint64_t              presetId = 0;
        std::optional<std::string> presetLabel;
        std::string                presetStatus;  // active or archived
        std::string                voiceState;
        std::optional<std::string> voiceEngine;
        std::optional<std::string> voiceId;
        std::vector<std::string>   truncated;  // JSON paths the server cut to fit
    };

    // A selected actor's current-load preference is separate from live approval.
    struct NpcActivation {
        std::string preference;
        std::uint64_t revision = 0;
        bool approved = false;
        std::string reason;
    };

    // A confirmed Custom-only save, never a full profile replacement.
    struct NpcCustom {
        std::uint64_t revision = 0;
        std::string text;
    };

    // Everything one request is fenced to. The answer must echo the context exactly and
    // describe the same reference; requestGeneration is local and never sent.
    struct NpcDetailsRequest {
        std::string         instanceId;
        std::string         clientId;
        std::uint64_t       contextRevision = 0;
        std::uint32_t       loadGeneration = 0;
        std::uint32_t       rid = 0;
        ReferenceProvenance provenance;
        std::uint64_t       requestGeneration = 0;
        bool                customEdit = false;
        std::uint64_t       characterId = 0;
        std::string         custom;
        bool                activation = false;
        std::string         activationRequestId;
        std::optional<std::string> preference;  // absent reads status; present explicitly saves
        std::uint64_t       expectedRevision = 0;
    };

    // One discover exchange: the fences it is sent under and the captured actors as JSON text.
    // Unlike status and preference, it covers up to 32 actors and approves them live.
    struct NpcDiscovery {
        std::string   requestId;
        std::string   instanceId;
        std::string   clientId;
        std::uint64_t contextRevision = 0;
        std::uint32_t loadGeneration = 0;
        std::string   actors;
    };

    // The outcome of one request. reason is a short allowlisted code for the page and log.
    struct NpcDetailsResult {
        std::uint64_t             requestGeneration = 0;
        NpcDetailsState           state = NpcDetailsState::UNAVAILABLE;
        std::string               reason;
        std::optional<NpcDetails> details;
        std::optional<NpcActivation> activation;
        std::optional<NpcCustom> custom;
    };

    // One HTTP exchange as the worker sees it. reached is false when no HTTP response
    // arrived (connection refused, timeout, oversized body); error then names the cause.
    struct NpcHttpResponse {
        bool        reached = false;
        int         status = 0;
        std::string body;
        std::string error;
    };

    // What the menu page shows on its NPC Details subpage. request is the generation of the
    // newest request of this menu session (0 before the first one), so the page can tell a
    // new answer from one it already showed.
    struct NpcPageView {
        NpcTarget                 target;
        NpcDetailsState           state = NpcDetailsState::IDLE;
        std::string               reason;
        std::uint64_t             request = 0;
        std::optional<NpcDetails> details;
        NpcDetailsState          customState = NpcDetailsState::IDLE;
        std::string              customReason;
        std::uint64_t            customRequest = 0;
        NpcDetailsState          activationState = NpcDetailsState::IDLE;
        std::string              activationReason;
        std::uint64_t            activationRequest = 0;
        std::optional<NpcActivation> activation;
        std::optional<NpcCustom> custom;
        // Shown only for the ready Details view: an opaque key of its exact server scope and the
        // highest expected revision of an earlier Custom save of that scope whose outcome is unknown.
        std::string              customScope;
        std::uint64_t            customUncertainRevision = 0;  // 0 when no unknown save matches
    };

    // The exact server scope a Custom save and a Details read are compared in. The API base is
    // fixed for the whole process, so the backend is the same for every record. A numeric
    // character ID is only meaningful together with its instance, client, context and load.
    struct NpcCustomScope {
        std::string   instanceId;
        std::string   clientId;
        std::uint64_t contextRevision = 0;
        std::uint32_t loadGeneration = 0;
        std::uint64_t characterId = 0;
        std::string   plugin;  // lower-case
        std::uint32_t localFormId = 0;

        // Every field must match; a different context or load is a different scope.
        bool operator==(const NpcCustomScope& argOther) const;
    };

    // Custom saves whose server outcome is unknown, kept for the whole process on the game thread
    // only (no lock). A record starts when the Custom worker accepts a request, which does not prove
    // that it was sent. It is settled only by server evidence that the expected revision is obsolete:
    // a ready Details read of the same scope with a higher profile revision, or a correlated Custom
    // success or revision_conflict. Timeouts, errors, cancellation, Reload and local context changes
    // never settle a record; a record of another scope stays dormant. Attempts at the same expected
    // revision of one scope share a record that keeps only the latest accepted request generation,
    // so the list grows only with explicit accepted saves at new revisions.
    class NpcCustomUncertainty {
    public:
        // The scope of one Details or Custom request, with the character ID the server confirmed.
        static NpcCustomScope scopeOf(const NpcDetailsRequest& argRequest, std::uint64_t argCharacterId);

        // A stable opaque key for the page: 32 hex characters of a one-way hash of the whole scope,
        // so no instance or client ID reaches the page; two different scopes share a key only by a
        // 128-bit hash collision.
        static std::string scopeKey(const NpcCustomScope& argScope);

        // Records one accepted attempt at argExpectedRevision; returns the scope's number of records.
        std::size_t recordAttempt(const NpcCustomScope& argScope, std::uint64_t argExpectedRevision, std::uint64_t argRequestGeneration);

        // Settles the scope's records below argRevision, which the server reported as current or
        // already passed. Returns the number of records settled.
        std::size_t settleBelow(const NpcCustomScope& argScope, std::uint64_t argRevision);

        // Applies one Custom worker result through its stored request generation; a result that
        // matches no record changes nothing. Returns the number of records settled.
        std::size_t applyResult(const NpcDetailsResult& argResult);

        // The highest expected revision with an unknown outcome in argScope, or 0.
        std::uint64_t highestUnknown(const NpcCustomScope& argScope) const;

    private:
        // One expected revision of one scope and the latest local request accepted for it. The worker
        // delivers no result older than its newest accepted request, so an earlier generation of the
        // same record can no longer arrive once a later one is accepted.
        struct Attempt {
            NpcCustomScope scope;
            std::uint64_t  expectedRevision = 0;
            std::uint64_t  request = 0;  // generation whose result may still arrive; 0 once consumed
        };

        std::vector<Attempt> memberAttempts;
    };

    // Builds requests, checks answers and writes the page's view. Holds no state.
    class NpcDetailsMessages {
    public:
        static constexpr auto        ROUTE = "/api/v1/game/character/details";
        static constexpr auto        CUSTOM_ROUTE = "/api/v1/game/character/custom";
        // Validates exact UTF-8, no NUL and at most 4000 code points; empty explicitly clears.
        static bool validCustomText(const std::string& argText);
        static constexpr auto        SCHEMA = "chim.character_details/1";
        static constexpr auto        ACTIVATION_ROUTE = "/api/v1/game/characters/activation";
        static constexpr std::size_t MAX_RESPONSE_BYTES = 65536;
        static constexpr std::size_t MAX_GOALS = 20;

        // The exact request body, or an empty string when any fence or target field is
        // out of range (the request is then not sent).
        static std::string requestBody(const NpcDetailsRequest& argRequest);

        // Turns one HTTP exchange into a result for argRequest. A 200 answer must have the
        // schema, echo the request's context exactly, name the same plugin and local form ID
        // and keep every field within the server's caps; otherwise it is UNAVAILABLE.
        static NpcDetailsResult readResponse(const NpcDetailsRequest& argRequest, const NpcHttpResponse& argResponse);

        // The exact discover body with plugin names lower-cased, or an empty string when the
        // actors are not an array of 1 to 32 objects that each have a string plugin.
        static std::string discoverBody(const NpcDiscovery& argDiscovery);

        // The approved RIDs of a discover acknowledgement, in its order, or nullopt unless it echoes
        // the fences, answers each sent actor exactly once and gives a consistent approval for each.
        static std::optional<std::vector<std::string>> readDiscoverAck(const NpcDiscovery& argDiscovery, const std::string& argAck);

        // The page's name for a state and a target status.
        static const char* stateName(NpcDetailsState argState);
        static const char* targetName(NpcTargetStatus argStatus);
    };

    // Fetches NPC Details on one worker thread, one request at a time. submit() replaces a
    // request that has not started yet, so nothing queues up; cancel() makes the request in
    // flight (and any older one) produce no result. The finished result is kept in one slot
    // that the game thread takes; the worker only calls argNotify, which must not block and
    // must not touch the game or PrismaUI. If the worker loop itself fails, the worker stops
    // accepting requests and the newest request that was not cancelled ends as UNAVAILABLE
    // with reason client_error, so the page is not left loading (see abandonAfterAbort).
    class NpcDetailsWorker {
    public:
        using Fetch = std::function<NpcHttpResponse(const std::string& argBody)>;

        // Total time for one exchange, including connect.
        static constexpr auto REQUEST_TIMEOUT = std::chrono::milliseconds(4000);

        // Uses the configured API base through the shared bounded HTTP client.
        NpcDetailsWorker(std::string argApiBase, Log& argLog, std::function<void()> argNotify, bool argActivation = false, bool argCustom = false);
        // Uses argFetch instead of HTTP (offline checks).
        NpcDetailsWorker(Fetch argFetch, Log& argLog, std::function<void()> argNotify, bool argActivation = false, bool argCustom = false);
        // Stops and joins the worker; bounded by one exchange.
        ~NpcDetailsWorker();

        NpcDetailsWorker(const NpcDetailsWorker&) = delete;
        NpcDetailsWorker& operator=(const NpcDetailsWorker&) = delete;

        // Starts the thread; false, with a log line, when it cannot be created.
        bool start();
        // Stops the thread and waits for the exchange in flight, if any.
        void stop();

        // Any thread: replaces the waiting request with argRequest. False when the worker
        // is not running, was stopped or aborted, or the request is malformed (no result follows).
        bool submit(const NpcDetailsRequest& argRequest);

        // Any thread: no result is kept for requests up to argGeneration, whether waiting,
        // in flight or finished but not yet taken.
        void cancel(std::uint64_t argGeneration);

        // Any thread: removes and returns the finished result, if any.
        std::optional<NpcDetailsResult> takeResult();

    private:
        // Worker loop: waits for a request, exchanges it and keeps its result.
        void run();
        // Recovery after the worker loop ended with an exception (thread entry only).
        void abandonAfterAbort() noexcept;
        // Calls the owner's notifier; a failure is logged and never ends the worker.
        void notifyOwner(const char* argGeneration) noexcept;
        // One HTTP exchange through the bounded client (see json_http.h).
        NpcHttpResponse httpFetch(const std::string& argBody) const;

        std::string                     memberApiBase;
        bool                            memberActivation = false;  // immutable route choice, per worker instance
        bool                            memberCustom = false;
        Fetch                           memberFetch;
        Log&                            memberLog;
        std::function<void()>           memberNotify;
        std::mutex                      memberMutex;
        std::condition_variable         memberCv;
        bool                            memberStopping = false;   // guarded by memberMutex
        bool                            memberRunning = false;    // guarded by memberMutex
        std::optional<NpcDetailsRequest> memberWaiting;           // guarded by memberMutex
        std::optional<std::uint64_t>     memberActiveGeneration;  // request in flight; guarded by memberMutex
        std::optional<NpcDetailsResult>  memberResult;            // guarded by memberMutex
        std::uint64_t                   memberCancelledUpTo = 0;  // guarded by memberMutex
        std::thread                     memberThread;
    };
}
