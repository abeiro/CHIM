// Implements RequestHandler: validates server notifications, keeps the local turn
// fences and runs the request worker that fetches stored requests and dialogue
// turns, captures game data, presents replies and posts each outcome with bounded retries.
// With an action adapter installed it also registers actions once per accepted context and
// claims each notified action exactly once. Dialogue-turn wire reading and writing live in
// DialogueTurnProtocol and the bounded HTTP exchanges in core/ApiWire; this file owns the
// queue, fences, deadlines, ledger, presentation, voice hand-off and progressive ordering.

#include "requests.h"

#include "features/actions/ActionSource.h"
#include "features/chat/DialogueTurnProtocol.h"
#include "chat.h"
#include "core/ApiWire.h"
#include "core/ServerUrl.h"
#include "voice.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <string>
#include <system_error>
#include <thread>

namespace chim {
    namespace {
        using json = nlohmann::json;
        using api::HTTP_MAX_TIMEOUT;
        using api::MIN_POST_ATTEMPT;
        using api::RESULT_POST_BACKOFF;
        using api::expiryMember;
        using api::postWithRetry;
        using api::stringMember;
        using api::transientStatus;

        constexpr auto        CAPTURE_WAIT = std::chrono::milliseconds(2000);
        // A query needs time for capture plus the result POST; with less left it is treated as expired.
        constexpr long long   MIN_QUERY_BUDGET_MS = 500;
        // A presentation observation is reported within its own budget, independent of the turn deadline.
        constexpr auto        PRESENTATION_REPORT_BUDGET = std::chrono::milliseconds(7000);
        constexpr std::size_t RECENT_IDS = 64;
        constexpr std::size_t LEDGER_ENTRIES = 32;
        constexpr std::size_t MAX_QUEUED_WORK = 8;
        constexpr auto        SCHEMA = "chim.request/1";
        constexpr auto        KIND_DIAGNOSTIC = "diagnostic.result";
        constexpr auto        KIND_PLAYER_LOCATION = "game.player_location";
        // S37 actions: the part of the server's result budget kept for the one result POST. An
        // action may start only until the budget minus this reserve.
        constexpr auto        ACTION_RESULT_RESERVE = HTTP_MAX_TIMEOUT;
        constexpr auto        BINDING_CAPTURE_WAIT = CAPTURE_WAIT;
        // Longest the worker waits for an adapter's execution, never past the start deadline.
        constexpr auto        ACTION_EXECUTE_WAIT = CAPTURE_WAIT;
        // A registration tries a timed-out capture, and a failed or 5xx post of the same bytes,
        // at most this many times each.
        constexpr int         MAX_REGISTER_ATTEMPTS = 2;
        // Action work cannot be interrupted once the worker starts it, so each item is bounded:
        // - action.ready: one claim (HTTP_MAX_TIMEOUT), one execution (ACTION_EXECUTE_WAIT plus
        //   the adapter's game-task grace, 1 s in the plugin) and one result post (HTTP_MAX_TIMEOUT),
        //   about 9 s;
        // - registration: two captures (BINDING_CAPTURE_WAIT plus grace each), two posts
        //   (HTTP_MAX_TIMEOUT each) and one RESULT_POST_BACKOFF, about 12.3 s.
        // Query and dialogue work queued meanwhile runs next, before any other action work.
        // Cancellation never waits for the worker: it is applied on the receive thread.
        constexpr std::size_t MAX_QUEUED_ACTION_READY = 1;

        // Ends a claimed action's ledger entry on every exit path, including an exception, so
        // the entry is not left claiming or running for the rest of the load. Finishing only
        // stops the ID being claimed again; it does not undo anything the action did.
        class LedgerFinish {
        public:
            // Remembers the entry to finish.
            LedgerFinish(ActionLedger& argLedger, std::string argActionId) : memberLedger(argLedger), memberActionId(std::move(argActionId)) {}

            // Finishes the entry; a failure here cannot be reported further and is ignored.
            ~LedgerFinish() {
                try {
                    memberLedger.finish(memberActionId, std::chrono::steady_clock::now());
                } catch (...) {
                    // The entry stays claiming or running, which only refuses that ID until the next load.
                }
            }

            LedgerFinish(const LedgerFinish&) = delete;
            LedgerFinish& operator=(const LedgerFinish&) = delete;

        private:
            ActionLedger& memberLedger;
            std::string   memberActionId;
        };

        // The speech delivery reason for a voiced reply that was truthfully not
        // presented. An expiry, a busy/timed-out/failed presentation task and a
        // game that is not ready are local failures (playback_failed), not a
        // cancellation by anyone.
        std::string voiceRefusalReason(const std::string& argPresentReason) {
            if (argPresentReason == "TARGET_UNAVAILABLE" || argPresentReason == "TARGET_CHANGED") {
                return "target_unavailable";
            }
            if (argPresentReason == "CONTEXT_CHANGED") {
                return "context_changed";
            }
            if (argPresentReason == "CANCELLED" || argPresentReason == "TURN_SUPERSEDED") {
                return "cancelled";
            }
            return "playback_failed";
        }

        // A 200 acknowledges a query result only if it accepted it for this
        // request, client and exact terminal outcome (compared as parsed JSON).
        bool acknowledgesResult(const json& argAck, const std::string& argRequestId, const json& argSubmitted) {
            if (!argAck.is_object() || !argSubmitted.is_object()) {
                return false;
            }
            const auto accepted = argAck.find("accepted");
            const auto request = argAck.find("request");
            if (accepted == argAck.end() || *accepted != true || request == argAck.end() || !request->is_object()) {
                return false;
            }
            const auto* requestId = stringMember(*request, "request_id");
            const auto* clientId = stringMember(*request, "client_id");
            const auto* status = stringMember(*request, "status");
            const auto* submittedClient = stringMember(argSubmitted, "client_id");
            const auto* submittedStatus = stringMember(argSubmitted, "status");
            if (!requestId || !clientId || !status || !submittedClient || !submittedStatus || *requestId != argRequestId ||
                *clientId != *submittedClient || *status != *submittedStatus) {
                return false;
            }
            const char* outcomeKey = *submittedStatus == "completed" ? "result" : "error";
            const auto  stored = request->find(outcomeKey);
            const auto  sent = argSubmitted.find(outcomeKey);
            return stored != request->end() && sent != argSubmitted.end() && *stored == *sent;
        }

        // The not_presented reason for a turn that is no longer active.
        const char* turnStateReason(TurnState argState) {
            return argState == TurnState::SUPERSEDED ? "TURN_SUPERSEDED" : "CANCELLED";
        }

        // The log field for a turn fetch that returned no usable 200 response.
        std::string turnFailureField(const TurnResponse& argResponse) {
            if (argResponse.tooLarge) {
                return " error=response_too_large limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES);
            }
            if (argResponse.status != 0) {
                return " http_status=" + std::to_string(argResponse.status);
            }
            return " error=" + httplib::to_string(argResponse.error);
        }
    }

    // Request and turn IDs are 1-64 characters of A-Z, a-z, 0-9, _ and -.
    bool validRequestId(std::string_view argId) {
        if (argId.empty() || argId.size() > 64) {
            return false;
        }
        return std::all_of(argId.begin(), argId.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        });
    }

    // Voice type editor IDs are 1-128 ASCII letters, digits or underscores.
    bool validVoiceType(std::string_view argEditorId) {
        if (argEditorId.empty() || argEditorId.size() > 128) {
            return false;
        }
        return std::all_of(argEditorId.begin(), argEditorId.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        });
    }

    // chim_probe only: derives the HTTP API base from a plain ws:// URL typed on its command line. A final "/ws"
    // route keeps the prefix in front of it; any other path keeps the probe's documented host-and-port form
    // (ws://127.0.0.1:8080/ -> http://127.0.0.1:8080). The plugin refuses that form in PluginConfig instead.
    std::string apiBaseFromWsUrl(std::string_view argWsUrl) {
        const auto url = ServerUrl::parse(argWsUrl);
        if (!url || url->scheme() != ServerUrl::Scheme::WS) {
            return {};
        }
        return url->endsWithWebSocketRoute() ? url->httpBase() : url->httpOrigin();
    }

    // Accepts a plain http:// base with an optional path prefix and trailing slash, returned without the slash.
    std::string validateApiBase(std::string_view argApiUrl) {
        const auto url = ServerUrl::parse(argApiUrl);
        return url && url->scheme() == ServerUrl::Scheme::HTTP ? url->httpBase() : std::string();
    }

    // Stores the settings and game interfaces; start() launches the worker.
    RequestHandler::RequestHandler(std::string argApiBase, Log& argLog, LocationSource& argLocation, GameContext& argContext, DialogueSource& argDialogue) :
        memberApiBase(std::move(argApiBase)),
        memberLog(argLog),
        memberLocation(argLocation),
        memberContext(argContext),
        memberDialogue(argDialogue) {}

    // Stops and joins the worker before the interfaces it uses go away.
    RequestHandler::~RequestHandler() {
        stop();
    }

    // Starts the worker once; a thread creation failure is logged and returns false.
    bool RequestHandler::start() {
        if (memberWorker.joinable()) {
            return true;
        }
        memberStopping = false;
        // A fresh flag, so a task still holding the flag of an earlier run keeps seeing its stop.
        memberActionStop = std::make_shared<std::atomic<bool>>(false);
        try {
            // The thread entry catches any exception escaping run(); recovery can still
            // terminate in MSVC Debug builds (see abandonAfterAbort). An
            // aborted worker closes enqueue() and drops the work it still held.
            memberWorker = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    memberStopping = true;
                    memberActionStop->store(true);
                    memberLog.writeFailure("request_worker_aborted", {}, {}, std::current_exception());
                    abandonAfterAbort();
                }
            });
        } catch (const std::system_error& e) {
            memberLog.write("request_worker_start_failed", "code=" + std::to_string(e.code().value()));
            return false;
        }
        return true;
    }

    // Sets the stop flag under the queue mutex, wakes the worker and joins it.
    // Items still queued are dropped; the item in progress finishes first.
    void RequestHandler::stop() {
        if (!memberWorker.joinable()) {
            return;
        }
        {
            std::lock_guard lock(memberQueueMutex);
            memberStopping = true;
        }
        memberActionStop->store(true);
        memberQueueCv.notify_all();
        memberWorker.join();
        memberLog.write("request_worker_stopped");
    }

    // Adds work to the bounded queue and wakes the worker. Query and dialogue items share
    // MAX_QUEUED_WORK slots; action items have their own: one action.ready (a second one is
    // dropped, never claimed) and one registration (a newer one replaces the queued one,
    // which could only be skipped as stale). When the worker is stopping or aborted, or the
    // item's lane is full, the new item is dropped with a log line.
    void RequestHandler::enqueue(WorkItem argItem) {
        const std::string id = argItem.id;
        const WorkKind    kind = argItem.kind;
        bool              stopping = false;
        bool              replaced = false;
        {
            std::lock_guard lock(memberQueueMutex);
            stopping = memberStopping;
            const auto sameKind = [kind](const WorkItem& argQueued) { return argQueued.kind == kind; };
            if (!stopping && kind == WorkKind::ACTION_REGISTER) {
                const auto queued = std::find_if(memberQueue.begin(), memberQueue.end(), sameKind);
                replaced = queued != memberQueue.end();
                if (replaced) {
                    *queued = std::move(argItem);
                } else {
                    memberQueue.push_back(std::move(argItem));
                }
                memberQueueCv.notify_one();
            } else if (!stopping && kind == WorkKind::ACTION_READY) {
                if (static_cast<std::size_t>(std::count_if(memberQueue.begin(), memberQueue.end(), sameKind)) < MAX_QUEUED_ACTION_READY) {
                    memberQueue.push_back(std::move(argItem));
                    memberQueueCv.notify_one();
                    return;
                }
            } else if (!stopping) {
                const auto queuedWork = std::count_if(memberQueue.begin(), memberQueue.end(), [](const WorkItem& argQueued) {
                    return argQueued.kind != WorkKind::ACTION_READY && argQueued.kind != WorkKind::ACTION_REGISTER;
                });
                if (static_cast<std::size_t>(queuedWork) < MAX_QUEUED_WORK) {
                    memberQueue.push_back(std::move(argItem));
                    memberQueueCv.notify_one();
                    return;
                }
            }
        }
        if (stopping) {
            memberLog.write("work_rejected", "id=" + id + " reason=worker_stopped");
        } else if (kind == WorkKind::ACTION_REGISTER) {
            if (replaced) {
                memberLog.write("action_register_superseded", "id=" + id + " reason=replaced_queued_registration");
            }
        } else if (kind == WorkKind::ACTION_READY) {
            memberLog.write("action_rejected", "action_id=" + id + " reason=action_slot_busy");
        } else {
            memberLog.write("work_queue_full", "id=" + id + " queued=" + std::to_string(MAX_QUEUED_WORK));
        }
    }

    // Worker loop: waits for work and runs one item at a time, logging any
    // exception, standard or not, so one bad item never stops the worker.
    void RequestHandler::run() {
        while (true) {
            WorkItem item;
            {
                std::unique_lock lock(memberQueueMutex);
                if (memberProgressive) {
                    memberQueueCv.wait_until(lock, memberNextSegmentPoll, [this]() { return memberStopping.load() || !memberQueue.empty(); });
                } else {
                    memberQueueCv.wait(lock, [this]() { return memberStopping.load() || !memberQueue.empty(); });
                }
                if (memberStopping) {
                    lock.unlock();
                    endSegments(false, "shutdown");
                    return;
                }
                if (memberQueue.empty()) {
                    lock.unlock();
                    pollSegmentsOrEnd();
                    continue;
                }
                // Query and dialogue work first, in arrival order; action work only when none is waiting.
                auto next = std::find_if(memberQueue.begin(), memberQueue.end(), [](const WorkItem& argQueued) {
                    return argQueued.kind != WorkKind::ACTION_READY && argQueued.kind != WorkKind::ACTION_REGISTER;
                });
                if (next == memberQueue.end()) {
                    next = memberQueue.begin();
                }
                item = std::move(*next);
                memberQueue.erase(next);
            }
            try {
                process(item);
            } catch (...) {
                endSegments(false, "playback_failed");
                memberLog.writeFailure("request_handler_error", "id=", item.id, std::current_exception());
            }
            // A due poll after the item has its own boundary, so its failure is not logged against this item.
            if (memberProgressive && std::chrono::steady_clock::now() >= memberNextSegmentPoll) {
                pollSegmentsOrEnd();
            }
        }
    }

    // Runs one poll and schedules the next. A throw ends the sequence fail closed and is logged as
    // segments_error with the turn it belonged to. The turn ID is copied before the poll, because the
    // poll or endSegments may reset the sequence; if that copy fails, the line is written without it.
    void RequestHandler::pollSegmentsOrEnd() {
        std::string turnId;
        try {
            if (memberProgressive) {
                turnId = memberProgressive->item.fences.turnId;
            }
            pollSegments();
        } catch (...) {
            const auto error = std::current_exception();
            endSegments(false, "playback_failed");
            memberLog.writeFailure("segments_error", turnId.empty() ? std::string_view() : std::string_view("turn_id="), turnId, error);
        }
        memberNextSegmentPoll = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    }

    // Recovery after the worker loop ended with an exception. Under the queue mutex it sets
    // the stop flag and takes the queue, so a racing enqueue() either queued before this
    // (and is dropped here) or logs its own work_rejected line. The loop can only end this
    // way between items, so no item is half processed. A queued item is only a notification
    // ID: its stored request, reply text, speech and fences have not been fetched, and the
    // result, snapshot and presentation reports all need them. Fetching or presenting now
    // would act on effects this worker never checked, so each item is dropped with a
    // work_rejected reason=worker_aborted line and nothing is posted; the server expires the
    // request or turn at its own deadline. The local queue is built inside the catch-all
    // (a Debug deque allocates), so ordinary throwing setup is caught. That is not a
    // no-terminate guarantee: in MSVC Debug builds a noexcept std::string move allocates and
    // calls std::terminate if that fails, and only a failure of the first small deque
    // allocation was tested here. If the queue or the mutex fails,
    // the items stay queued, the stop flag is still set so enqueue() stays closed, and that
    // is logged.
    void RequestHandler::abandonAfterAbort() noexcept {
        try {
            std::deque<WorkItem> dropped;
            {
                std::lock_guard lock(memberQueueMutex);
                memberStopping = true;
                dropped.swap(memberQueue);
            }
            for (const auto& item : dropped) {
                try {
                    memberLog.write("work_rejected", "id=" + item.id + " reason=worker_aborted");
                } catch (...) {
                    // The line could not be built; the item is dropped either way.
                }
            }
            endSegments(false, "playback_failed");
        } catch (...) {
            memberStopping = true;
            memberLog.writeFailure("request_recovery_error", {}, {}, std::current_exception());
        }
    }

    // Sends one work item to the handler for its kind.
    void RequestHandler::process(const WorkItem& argItem) {
        switch (argItem.kind) {
        case WorkKind::REQUEST:
            handleRequest(argItem.id, argItem.clientId, argItem.load);
            break;
        case WorkKind::TURN_CAPTURE:
            handleTurnCapture(argItem);
            break;
        case WorkKind::TURN_REPLY:
            handleTurnReply(argItem);
            break;
        case WorkKind::TURN_SEGMENTS:
            beginSegments(argItem);
            break;
        case WorkKind::ACTION_READY:
            handleActionReady(argItem.action);
            break;
        case WorkKind::ACTION_REGISTER:
            registerActions(argItem.context);
            break;
        }
    }

    // Receive thread: records the connection change in the game context.
    void RequestHandler::onConnection(const std::string& argClientId) {
        // A new connection is a new context revision: anything fenced to the old
        // connection is rejected locally from this moment on.
        memberContext.setConnection(argClientId);
    }

    // Receive thread. Parses, applies control messages to the local fences at
    // once and queues HTTP work; never waits on HTTP or the game thread.
    void RequestHandler::onNotification(const std::string& argDataJson, const std::string& argClientId) {
        const auto data = parseBoundedJson(argDataJson);
        if (!data.is_object()) {
            return;
        }
        const auto* event = stringMember(data, "event");
        if (!event) {
            return;
        }
        if (*event == "request.ready") {
            const auto* requestId = stringMember(data, "request_id");
            if (!requestId || !validRequestId(*requestId)) {
                memberLog.write("request_rejected", "reason=invalid_request_id");
                return;
            }
            // The load context is copied here, before any HTTP, so a load that
            // starts during the fetch makes the later capture fail with LOAD_CHANGED.
            enqueue({ WorkKind::REQUEST, *requestId, argClientId, memberLocation.loadContext(), {} });
            return;
        }
        if (*event == "action.ready") {
            // A notification only names an action; the worker decides whether to claim it.
            ActionReady ready;
            const auto  refusal = ActionProtocol::parseReady(argDataJson, ready);
            if (!refusal.empty()) {
                memberLog.write("action_rejected", "reason=" + refusal);
                return;
            }
            if (!memberActions) {
                memberLog.write("action_rejected", "action_id=" + ready.actionId + " reason=actions_disabled");
                return;
            }
            if (ready.instanceId != memberContext.instanceId()) {
                memberLog.write("action_rejected", "action_id=" + ready.actionId + " reason=wrong_game_instance");
                return;
            }
            WorkItem item;
            item.kind = WorkKind::ACTION_READY;
            item.id = ready.actionId;
            item.clientId = argClientId;
            item.action = std::move(ready);
            enqueue(std::move(item));
            return;
        }
        if (*event != "dialogue.turn" && *event != "dialogue.cancel") {
            return;
        }

        TurnNotice notice;
        if (!DialogueTurnProtocol::readNotice(data, notice)) {
            memberLog.write("turn_rejected", "reason=malformed_notification");
            return;
        }
        const auto& fences = notice.fences;
        const auto  fields = fenceFields(fences);
        if (fences.instanceId != memberContext.instanceId()) {
            memberLog.write("turn_rejected", fields + " reason=wrong_game_instance");
            return;
        }

        if (notice.cancel) {
            memberContext.cancelTurn(fences.turnRevision);
            memberLog.write("turn_cancel_received", fields);
            return;
        }
        const auto& phase = notice.phase;
        if (!phase) {
            memberLog.write("turn_rejected", fields + " reason=malformed_notification");
            return;
        }
        if (*phase == "failed") {
            memberContext.cancelTurn(fences.turnRevision);
            memberLog.write("turn_failed_notified", fields);
            return;
        }
        if (*phase == "capture") {
            if (!memberContext.isCurrent(fences.contextRevision)) {
                memberLog.write("turn_rejected", fields + " reason=context_changed");
                return;
            }
            if (!memberContext.beginTurn(fences.turnRevision)) {
                memberLog.write("turn_rejected", fields + " reason=not_newest_turn");
                return;
            }
            enqueue({ WorkKind::TURN_CAPTURE, fences.turnId, argClientId, {}, fences });
            return;
        }
        if (*phase == "segments") {
            enqueue({ WorkKind::TURN_SEGMENTS, fences.turnId, argClientId, {}, fences });
            return;
        }
        if (*phase == "reply") {
            enqueue({ WorkKind::TURN_REPLY, fences.turnId, argClientId, {}, fences });
            return;
        }
        memberLog.write("turn_rejected", fields + " reason=unknown_phase");
    }

    // Context publisher thread: queues the one registration of an accepted ready context.
    // Without an action adapter nothing is queued, so the plain path costs nothing.
    void RequestHandler::onContextPublished(const ContextSnapshot& argContext) {
        if (!memberActions || !argContext.ready) {
            return;
        }
        WorkItem item;
        item.kind = WorkKind::ACTION_REGISTER;
        item.id = "action_register#" + std::to_string(argContext.revision);
        item.clientId = argContext.clientId;
        item.context = argContext;
        enqueue(std::move(item));
    }

    // True when the key is in the recent-ID cache (worker only).
    bool RequestHandler::seen(const std::string& argKey) const {
        return std::find(memberRecent.begin(), memberRecent.end(), argKey) != memberRecent.end();
    }

    // Adds a key to the recent-ID cache, evicting the oldest beyond RECENT_IDS.
    void RequestHandler::remember(const std::string& argKey) {
        if (!seen(argKey)) {
            memberRecent.push_back(argKey);
            if (memberRecent.size() > RECENT_IDS) {
                memberRecent.pop_front();
            }
        }
    }

    // ----- S5a: stored requests and the read-only player-location query -----

    // Handles request.ready: fetches the stored request, logs a diagnostic result or
    // answers a valid player-location query for this client. The ID is remembered only
    // once the request is accepted as one of those kinds, so earlier failures may be
    // retried by a later notification.
    void RequestHandler::handleRequest(const std::string& argRequestId, const std::string& argClientId, const LoadContext& argContext) {
        const std::string idField = "request_id=" + argRequestId;
        if (seen(argRequestId)) {
            memberLog.write("request_duplicate_ignored", idField);
            return;
        }
        memberLog.write("request_ready", idField);

        // The query's local deadline is measured from here, so fetch time is
        // taken out of the server's remaining budget, never added to it.
        const auto fetchStart = std::chrono::steady_clock::now();

        // Fetch failures are not remembered, so a later request.ready for the same ID may retry.
        auto       client = makeApiClient(memberApiBase, HTTP_MAX_TIMEOUT);
        const auto response = client.Get("/api/v1/requests/" + argRequestId);
        if (!response) {
            memberLog.write("request_fetch_failed", idField + " error=" + httplib::to_string(response.error()));
            return;
        }
        if (response->status != 200) {
            memberLog.write("request_fetch_failed", idField + " http_status=" + std::to_string(response->status));
            return;
        }

        const auto doc = parseBoundedJson(response->body);
        const auto reject = [&](const char* argReason) {
            memberLog.write("request_rejected", idField + " reason=" + argReason);
        };
        if (!doc.is_object()) {
            reject("malformed_json");
            return;
        }
        const auto* schema = stringMember(doc, "schema");
        const auto* requestId = stringMember(doc, "request_id");
        const auto* kind = stringMember(doc, "kind");
        const auto* status = stringMember(doc, "status");
        const auto* target = stringMember(doc, "client_id");
        if (!schema || *schema != SCHEMA || !requestId || !kind || !status || !target) {
            reject("malformed_envelope");
            return;
        }
        if (*requestId != argRequestId) {
            reject("request_id_mismatch");
            return;
        }

        if (*kind == KIND_DIAGNOSTIC) {
            // Inert data: logged, never interpreted. Not bound to the current connection.
            const auto result = doc.find("result");
            if (*status != "completed" || result == doc.end() || !result->is_object() || result->size() != 1 ||
                !stringMember(*result, "text")) {
                reject("malformed_diagnostic");
                return;
            }
            remember(argRequestId);
            memberLog.write("result_received", idField + " kind=" + KIND_DIAGNOSTIC + " payload=" + escapeControls(dumpJson(*result)));
            return;
        }
        if (*kind != KIND_PLAYER_LOCATION) {
            reject("unknown_kind");
            return;
        }

        // From here the query is not handled again while its ID is retained in
        // the bounded recent-ID cache (RECENT_IDS, oldest evicted first).
        remember(argRequestId);
        if (argClientId.empty() || *target != argClientId) {
            reject("wrong_target");
            return;
        }
        if (*status != "pending") {
            memberLog.write("request_rejected", idField + " reason=not_pending status=" + escapeControls(*status));
            return;
        }
        const auto expiresMs = expiryMember(doc);
        if (expiresMs < 0) {
            reject("invalid_expiry");
            return;
        }
        const auto localDeadline = fetchStart + std::chrono::milliseconds(expiresMs);
        if (localDeadline - std::chrono::steady_clock::now() < std::chrono::milliseconds(MIN_QUERY_BUDGET_MS)) {
            reject("expired");
            return;
        }
        answerLocationQuery(argRequestId, argClientId, argContext, localDeadline);
    }

    // Captures the player location within the remaining budget and posts the completed or failed result.
    // A result that would arrive after the local deadline is dropped instead of posted, and a
    // non-finite position is reported as GAME_NOT_READY.
    void RequestHandler::answerLocationQuery(const std::string& argRequestId, const std::string& argClientId, const LoadContext& argContext,
        std::chrono::steady_clock::time_point argLocalDeadline) {
        const std::string idField = "request_id=" + argRequestId;
        const auto        remaining = std::chrono::duration_cast<std::chrono::milliseconds>(argLocalDeadline - std::chrono::steady_clock::now());
        const auto        wait = (std::min)(std::chrono::milliseconds(CAPTURE_WAIT), remaining - std::chrono::milliseconds(MIN_QUERY_BUDGET_MS / 2));

        memberLog.write("query_capture_started", idField + " wait_ms=" + std::to_string(wait.count()) +
                                                " load_generation=" + std::to_string(argContext.generation));
        CaptureOutcome outcome;
        try {
            outcome = memberLocation.capture(argContext, wait);
        } catch (const std::exception&) {
            outcome = {};
            outcome.errorCode = "INTERNAL_ERROR";
            outcome.errorMessage = "capture failed";
        }
        if (std::chrono::steady_clock::now() >= argLocalDeadline) {
            memberLog.write("query_dropped", idField + " reason=deadline_passed");
            return;
        }

        json body = { { "client_id", argClientId } };
        if (outcome.errorCode.empty()) {
            const auto& loc = outcome.location;
            if (!std::isfinite(loc.x) || !std::isfinite(loc.y) || !std::isfinite(loc.z)) {
                outcome.errorCode = "GAME_NOT_READY";
                outcome.errorMessage = "player position is not available";
            } else {
                body["status"] = "completed";
                body["result"] = {
                    { "cell", { { "id", formIdHex(loc.cell.id) }, { "name", optionalText(loc.cell.name) }, { "interior", loc.interior } } },
                    { "worldspace", loc.worldspace ? formJson(*loc.worldspace) : json(nullptr) },
                    { "location", loc.location ? formJson(*loc.location) : json(nullptr) },
                    { "position", { { "x", loc.x }, { "y", loc.y }, { "z", loc.z } } },
                    { "load_generation", loc.loadGeneration },
                };
            }
        }
        if (!outcome.errorCode.empty()) {
            body["status"] = "failed";
            body["error"] = { { "code", outcome.errorCode }, { "message", outcome.errorMessage } };
        }

        // 'submitted' is the body as the server will parse it.
        const auto serialized = dumpJson(body);
        const auto submitted = parseBoundedJson(serialized);
        const auto summary = idField + " status=" + body["status"].get<std::string>() +
                             (outcome.errorCode.empty() ? std::string() : " error_code=" + outcome.errorCode);
        postWithRetry(memberApiBase, memberLog, memberStopping, "/api/v1/game/requests/" + argRequestId + "/result", serialized, argLocalDeadline,
            "query_result", summary, [&](const std::string& argAck) { return acknowledgesResult(parseBoundedJson(argAck), argRequestId, submitted); });
    }

    // ----- S5b/S5c: one targeted text dialogue turn -----

    // Capture phase of a dialogue turn: re-checks the local fences, fetches and validates
    // the turn, then captures the target snapshot on the game thread. The snapshot, or the
    // capture error, is posted with bounded retries; a context change after the capture
    // is reported as CONTEXT_CHANGED.
    void RequestHandler::handleTurnCapture(const WorkItem& argItem) {
        const auto& fences = argItem.fences;
        const auto  fields = fenceFields(fences);
        const auto  key = fences.turnId + "#capture";
        if (seen(key)) {
            memberLog.write("turn_duplicate_ignored", fields + " phase=capture");
            return;
        }
        remember(key);
        // Checked again after waiting in the queue: a load, menu, cell change,
        // reconnect, cancel or newer turn since receipt rejects it here.
        if (!memberContext.isCurrent(fences.contextRevision)) {
            memberLog.write("turn_rejected", fields + " reason=context_changed");
            return;
        }
        if (memberContext.turnState(fences.turnRevision) != TurnState::ACTIVE) {
            memberLog.write("turn_rejected", fields + " reason=" + turnStateReason(memberContext.turnState(fences.turnRevision)));
            return;
        }
        memberLog.write("turn_capture_ready", fields);

        const auto fetchStart = std::chrono::steady_clock::now();
        const auto response = getTurnResource(memberApiBase, HTTP_MAX_TIMEOUT, DialogueTurnProtocol::turnPath(fences.turnId));
        if (response.status != 200) {
            memberLog.write("turn_fetch_failed", fields + turnFailureField(response));
            return;
        }
        CaptureTurn turn;
        const auto  rejection = DialogueTurnProtocol::readCaptureTurn(response.body, fences, argItem.clientId, turn);
        if (!rejection.empty()) {
            memberLog.write("turn_rejected", fields + " reason=" + rejection);
            return;
        }
        const auto localDeadline = fetchStart + std::chrono::milliseconds(turn.expiresMs);
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(localDeadline - std::chrono::steady_clock::now());
        if (remaining < std::chrono::milliseconds(MIN_QUERY_BUDGET_MS)) {
            memberLog.write("turn_rejected", fields + " reason=expired");
            return;
        }

        SnapshotOutcome outcome;
        try {
            outcome = memberDialogue.captureTurn(fences, turn.rid, (std::min)(std::chrono::milliseconds(CAPTURE_WAIT), remaining - std::chrono::milliseconds(MIN_QUERY_BUDGET_MS / 2)));
        } catch (const std::exception&) {
            outcome = {};
            outcome.errorCode = "INTERNAL_ERROR";
            outcome.errorMessage = "capture failed";
        }
        if (std::chrono::steady_clock::now() >= localDeadline) {
            memberLog.write("turn_capture_dropped", fields + " reason=deadline_passed");
            return;
        }
        if (outcome.errorCode.empty() && !memberContext.isCurrent(fences.contextRevision)) {
            // The context changed after the game-thread read: report that instead of an outdated snapshot.
            outcome = {};
            outcome.errorCode = "CONTEXT_CHANGED";
            outcome.errorMessage = "the game context changed after the capture";
        }

        if (outcome.errorCode.empty()) {
            const auto ctx = memberContext.snapshot();
            const auto approval = ctx.revision == fences.contextRevision
                ? approveActors(ctx, DialogueTurnProtocol::activationActors(outcome.snapshot), fences.turnId, localDeadline) : std::nullopt;
            if (!approval || approval->size() != 1) {
                outcome = {};
                outcome.errorCode = "ACTOR_NOT_APPROVED";
                outcome.errorMessage = "activation was refused or could not be confirmed";
            }
        }
        const auto report = DialogueTurnProtocol::snapshotReport(argItem.clientId, fences, outcome);
        postWithRetry(memberApiBase, memberLog, memberStopping, report.path, report.body, localDeadline, "turn_snapshot", report.summary,
            [&](const std::string& argAck) { return DialogueTurnProtocol::acknowledgesSnapshot(argAck, fences, report.body); }, true);
        // Follow from capture as well as notification, so a missed line-ready hint cannot stall playback.
        if (turn.segmented && outcome.errorCode.empty()) {
            beginSegments(argItem);
        }
    }

    // Reply phase of a dialogue turn: checks the ledger and the local fences, fetches and
    // validates the reply and any speech metadata, then presents it once. A voiced reply
    // is handed to the voice player or refused with a reason, and every known outcome is
    // recorded in the ledger and reported.
    void RequestHandler::handleTurnReply(const WorkItem& argItem) {
        const auto& fences = argItem.fences;
        const auto  fields = fenceFields(fences);
        if (fences.turnRevision <= memberSegmentFloor) {
            return; // segmented replies own their own presentation and receipt lifecycle
        }
        // The ledger decides duplicates before any fence, so a reply that was
        // already presented is never shown again nor reported as superseded.
        ledgerSync();
        if (const auto* entry = ledgerFind(fences.turnId)) {
            if (entry->fences.contextRevision != fences.contextRevision || entry->fences.turnRevision != fences.turnRevision ||
                entry->fences.instanceId != fences.instanceId) {
                memberLog.write("turn_duplicate_ignored", fields + " phase=reply reason=fence_conflict");
                return;
            }
            if (entry->outcome == Presentation::UNKNOWN) {
                memberLog.write("turn_duplicate_ignored", fields + " phase=reply reason=outcome_unknown");
                return;
            }
            // A repeat gets the same answer: the recorded outcome is reported again.
            memberLog.write("turn_duplicate_resent", fields + " phase=reply");
            reportPresentation(fences, entry->outcome == Presentation::PRESENTED, entry->reason);
            return;
        }
        if (fences.turnRevision <= memberLedgerFloor) {
            // Its outcome may have been dropped from the ledger: fail closed.
            memberLog.write("turn_duplicate_ignored", fields + " phase=reply reason=outcome_evicted");
            return;
        }
        // Local fences first: a changed context or a cancelled/newer turn is
        // rejected even if the server has not yet heard about the change.
        if (!memberContext.isCurrent(fences.contextRevision)) {
            memberLog.write("turn_reply_rejected", fields + " reason=CONTEXT_CHANGED");
            finishReply(fences, Presentation::NOT_PRESENTED, "CONTEXT_CHANGED");
            return;
        }
        const auto state = memberContext.turnState(fences.turnRevision);
        if (state != TurnState::ACTIVE) {
            memberLog.write("turn_reply_rejected", fields + " reason=" + turnStateReason(state));
            finishReply(fences, Presentation::NOT_PRESENTED, turnStateReason(state));
            return;
        }

        const auto fetchStart = std::chrono::steady_clock::now();
        const auto response = getTurnResource(memberApiBase, HTTP_MAX_TIMEOUT, DialogueTurnProtocol::turnPath(fences.turnId));
        if (response.status != 200) {
            memberLog.write("turn_fetch_failed", fields + turnFailureField(response));
            return;
        }
        auto       reply = DialogueTurnProtocol::readReplyTurn(response.body, fences);
        const auto reject = [&](const std::string& argReason) {
            memberLog.write("turn_reply_rejected", fields + " reason=" + argReason);
        };
        if (reply.segmented) {
            beginSegments(argItem);
            return;
        }
        if (!reply.rejection.empty()) {
            reject(reply.rejection);
            if (!reply.notPresentedReason.empty()) {
                finishReply(fences, Presentation::NOT_PRESENTED, reply.notPresentedReason);
            }
            return;
        }
        const auto localDeadline = fetchStart + std::chrono::milliseconds(reply.expiresMs);
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(localDeadline - std::chrono::steady_clock::now());
        if (remaining <= std::chrono::milliseconds(0)) {
            reject("EXPIRED");
            finishReply(fences, Presentation::NOT_PRESENTED, "EXPIRED");
            return;
        }
        DialogueTurnProtocol::readReplySpeech(reply, fences, argItem.clientId);
        if (!reply.speechRejection.empty()) {
            reject(reply.speechRejection);
            return;
        }

        // S7: a reply with reply.speech is also spoken. Its owner and state were checked by the
        // reader; the voice player is checked here, before anything is presented or downloaded.
        auto& voice = reply.voice;
        if (voice) {
            if (!memberVoice) {
                // No voice player at all: a voiced reply is never shown as text
                // only, which would look like a silent success. (The plugin always
                // installs one; when its worker failed to start, dispatch reports
                // not_spoken instead.)
                memberLog.write("turn_voice_unavailable", fields + " speech_id=" + voice->speech.speechId);
                reject("voice_unavailable");
                return;
            }
            if (memberVoice->seen(voice->speech.speechId)) {
                reject("speech_duplicate");
                return;
            }
            voice->deadline = localDeadline;
            if (!reply.spokenTextFits) {
                memberLog.write("turn_voice_text_unbounded", fields + " speech_id=" + voice->speech.speechId);
            }
        }

        PresentOutcome outcome;
        try {
            const auto wait = (std::min)(std::chrono::milliseconds(CAPTURE_WAIT), remaining);
            if (reply.narration) {
                outcome = memberDialogue.presentNarrationTurn(fences, reply.rid, reply.expected, reply.speaker, reply.text, reply.segments,
                    voice.has_value(), localDeadline, wait);
            } else if (voice) {
                outcome = memberDialogue.presentVoicedTurn(fences, reply.rid, reply.expected, reply.speaker, reply.text, localDeadline, wait);
            } else {
                outcome = memberDialogue.presentTurn(fences, reply.rid, reply.expected, reply.speaker, reply.text, localDeadline, wait);
            }
        } catch (const std::exception&) {
            outcome = {};
            outcome.unknown = true;
        }
        if (voice && (outcome.presented || outcome.unknown)) {
            // Dispatched without waiting for playback. After an unknown
            // presentation the voice still re-checks its own claim on the game
            // thread, so it only plays if the voiced claim really happened.
            memberLog.write("turn_voice_dispatched", fields + " speech_id=" + voice->speech.speechId);
            memberVoice->dispatch(std::move(*voice));
        } else if (voice) {
            // Known refusal: the voiced claim never happened, so the audio is
            // never fetched or played, but the server still gets exactly one
            // not_spoken for this speech with the turn's original fences.
            const auto reason = voiceRefusalReason(outcome.reason);
            memberLog.write("turn_voice_refused", fields + " speech_id=" + voice->speech.speechId + " reason=" + reason);
            memberVoice->refuse(std::move(*voice), reason);
        }
        if (outcome.unknown) {
            // The game thread started the presentation task but it did not
            // finish in time: whether the text was shown is not known, so no
            // outcome is claimed.
            memberLog.write("turn_presentation_unknown", fields);
            finishReply(fences, Presentation::UNKNOWN, {});
            return;
        }
        if (outcome.presented) {
            memberLog.write("turn_presented", fields + " speaker=" + escapeControls(reply.speaker) + " text=" + escapeControls(reply.text));
            finishReply(fences, Presentation::PRESENTED, {});
        } else {
            memberLog.write("turn_not_presented", fields + " reason=" + outcome.reason);
            finishReply(fences, Presentation::NOT_PRESENTED, outcome.reason);
        }
    }

    // One current sequence; the monotonic floor prevents late hints from restarting uncertain playback.
    void RequestHandler::beginSegments(const WorkItem& argItem) {
        if (!memberVoice || argItem.fences.turnRevision <= memberSegmentFloor ||
            !memberContext.isCurrent(argItem.fences.contextRevision) ||
            memberContext.turnState(argItem.fences.turnRevision) != TurnState::ACTIVE) {
            return;
        }
        endSegments(false, "cancelled");
        memberSegmentFloor = argItem.fences.turnRevision;
        ProgressiveTurn turn;
        turn.outputHold = memberVoice->outputGate().acquire();
        turn.item = argItem;
        turn.loadGeneration = memberContext.snapshot().loadGeneration;
        turn.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(180);
        memberProgressive = std::move(turn);
        memberNextSegmentPoll = std::chrono::steady_clock::now();
    }

    // Stop audio first, then release the retained game/chat ownership. No additional receipt is invented.
    void RequestHandler::endSegments(bool argSpoken, const std::string& argReason, bool argCancelServer) {
        if (!memberProgressive) {
            return;
        }
        auto turn = std::move(*memberProgressive);
        memberProgressive.reset();
        if (!argSpoken) {
            memberContext.cancelTurn(turn.item.fences.turnRevision);
            memberVoice->cancelTurn(turn.item.fences.turnId, argReason);
        }
        if (turn.lastJob) {
            // The exact current line goes with the ending; earlier lines were replaced only after a spoken ticket and receipt.
            memberVoice->endSequence(*turn.lastJob, argSpoken, argReason, std::move(turn.ticket), std::move(turn.outputHold));
        }
        memberLog.write("segments_ended", fenceFields(turn.item.fences) + " spoken=" + (argSpoken ? "1" : "0") + " reason=" + argReason);
        if (!argSpoken && argCancelServer) {
            // Best effort with the original fences. A durable final failure already prevents further delivery.
            // The acknowledgement echoes the whole turn, so it is read with the turn limit.
            const auto response = postTurnRequest(memberApiBase, HTTP_MAX_TIMEOUT, DialogueTurnProtocol::CANCEL_PATH,
                DialogueTurnProtocol::cancelBody(turn.item.fences, turn.item.clientId, turn.loadGeneration));
            memberLog.write("segments_cancel_attempted", "turn_id=" + turn.item.fences.turnId + " http_status=" + std::to_string(response.status) +
                (response.tooLarge ? " error=response_too_large limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES) : std::string()));
        }
    }

    // Poll one bounded list, validate the whole prefix, then dispatch at most one new line.
    // Server receipts and the local ticket must agree before moving forward; retrieval is never acknowledgement.
    void RequestHandler::pollSegments() {
        if (!memberProgressive) {
            return;
        }
        auto& sequence = *memberProgressive;
        const auto& item = sequence.item;
        const auto& fences = item.fences;
        const auto ctx = memberContext.snapshot();
        if (!memberContext.isCurrent(fences.contextRevision) || ctx.clientId != item.clientId ||
            (!sequence.presented && memberContext.turnState(fences.turnRevision) != TurnState::ACTIVE) ||
            (sequence.presented && !memberContext.voiceCurrent(fences.contextRevision, fences.turnRevision))) {
            // The panel's Cancel, hotkey or close button for this exact turn, in this unchanged context, is a
            // cancellation; every other loss is a context change. The server cancel is still attempted.
            const bool byPlayer = ctx.clientId == item.clientId && memberContext.playerCancelled(fences.contextRevision, fences.turnRevision);
            endSegments(false, byPlayer ? "cancelled" : "context_changed");
            return;
        }
        const auto fetchStart = std::chrono::steady_clock::now();
        if (fetchStart >= sequence.deadline) {
            endSegments(false, "playback_failed");
            return;
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(sequence.deadline - fetchStart);
        const auto fetchTimeout = (std::max)(std::chrono::milliseconds(1), (std::min)(remaining, HTTP_MAX_TIMEOUT));
        const auto path = DialogueTurnProtocol::turnPath(fences.turnId);
        // An oversized body is a definite refusal: stop once with the existing failure reason; spoken receipts stay recorded.
        const auto refuseTooLarge = [&](const char* argResource) {
            memberLog.write("segments_response_too_large", fenceFields(fences) + " resource=" + argResource +
                " limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES));
            endSegments(false, "playback_failed");
        };
        const SegmentIdentity identity{ fences, item.clientId, sequence.loadGeneration, ctx.loadGeneration };
        const auto response = getTurnResource(memberApiBase, fetchTimeout, path);
        if (response.tooLarge) {
            refuseTooLarge("turn");
            return;
        }
        if (response.status == 0 || transientStatus(response.status)) {
            return;
        }
        const auto state = response.status == 200 ? DialogueTurnProtocol::readSegmentTurn(response.body, identity) : SegmentTurnState::MISMATCH;
        if (state == SegmentTurnState::MISMATCH) {
            endSegments(false, "playback_failed");
            return;
        }
        if (state == SegmentTurnState::WAITING) {
            return;
        }
        if (state == SegmentTurnState::ENDED) {
            endSegments(false, "cancelled");
            return;
        }
        const auto listResponse = getTurnResource(memberApiBase, fetchTimeout, path + "/speeches");
        if (listResponse.tooLarge) {
            refuseTooLarge("speeches");
            return;
        }
        if (listResponse.status == 0 || transientStatus(listResponse.status)) {
            return;
        }
        if (listResponse.status != 200) {
            endSegments(false, "playback_failed");
            return;
        }
        auto list = DialogueTurnProtocol::readSegmentList(listResponse.body, identity, sequence.format, sequence.roles ? &*sequence.roles : nullptr,
            sequence.lines, sequence.target);
        if (!list.endReason.empty()) {
            endSegments(false, list.endReason);
            return;
        }
        // The accepted prefix: its format, roles and line descriptions are frozen and must be repeated by every later list.
        sequence.format = list.format;
        sequence.roles = list.roles;
        sequence.lines = std::move(list.descriptions);
        sequence.target = list.target;
        if (!advanceSegmentTicket(list)) {
            return;
        }
        for (std::size_t index = 0; index < sequence.completed; ++index) {
            if (list.lines[index].delivery != "spoken") {
                endSegments(false, "playback_failed");
                return;
            }
        }
        if (list.complete && sequence.completed == list.lines.size()) {
            finishSegments(list, identity, listResponse.body);
            return;
        }
        if (list.expiresMs <= 0) {
            endSegments(false, "playback_failed");
            return;
        }
        sequence.deadline = (std::min)(sequence.deadline, fetchStart + std::chrono::milliseconds(list.expiresMs));
        if (sequence.completed == list.lines.size()) {
            return; // more model/TTS work is still pending
        }
        // A receipt without our own playback record is uncertain, not permission to skip/replay.
        for (std::size_t index = 0; index < list.lines.size(); ++index) {
            if ((index < sequence.completed && list.lines[index].delivery != "spoken") ||
                (index >= sequence.completed && !list.lines[index].delivery.empty())) {
                endSegments(false, "playback_failed");
                return;
            }
        }
        presentNextSegment(list, ctx.loadGeneration);
    }

    // The current line's local ticket and its server receipt must agree before the sequence moves past it. A line
    // still playing, or a receipt still being posted, waits for the next poll; nothing is ever replayed.
    bool RequestHandler::advanceSegmentTicket(const SegmentList& argList) {
        auto&       sequence = *memberProgressive;
        const auto& fences = sequence.item.fences;
        const auto& lines = argList.lines;
        if (!sequence.ticket) {
            return true;
        }
        if (!sequence.ticket->ended()) {
            return false;
        }
        if (!sequence.ticket->spoken()) {
            const auto  reason = sequence.ticket->reason();
            const auto& job = sequence.ticket->job();
            if (argList.complete && sequence.completed < lines.size() && job.speech.speechId == lines[sequence.completed].meta.speechId
                && job.fences.turnId == fences.turnId && job.fences.instanceId == fences.instanceId
                && job.fences.contextRevision == fences.contextRevision && job.fences.turnRevision == fences.turnRevision
                && job.clientId == sequence.item.clientId && job.loadGeneration == sequence.loadGeneration
                && memberContext.voiceCurrent(fences.contextRevision, fences.turnRevision)
                && std::chrono::steady_clock::now() < sequence.deadline
                && std::all_of(lines.begin(), lines.begin() + sequence.completed, [](const SegmentLine& argLine) { return argLine.delivery == "spoken"; })) {
                const auto& current = lines[sequence.completed];
                if (current.delivery.empty()) {
                    return false; // Use the existing receipt/deadline wait; never replay while its POST is still in flight.
                }
                if (current.delivery == "not_spoken" && current.deliveryReason && validDeliveryReason(*current.deliveryReason)
                    && *current.deliveryReason == reason) {
                    // Preserve the real failed ending while its exact durable receipt settles the chat result.
                    endSegments(false, reason, false);
                    return false;
                }
            }
            endSegments(false, reason);
            return false;
        }
        if (sequence.completed < lines.size() && sequence.ticket->job().speech.speechId == lines[sequence.completed].meta.speechId) {
            if (lines[sequence.completed].delivery.empty()) {
                return false; // the bounded receipt retries may still be running; never replay
            }
            if (lines[sequence.completed].delivery != "spoken") {
                endSegments(false, "playback_failed");
                return false;
            }
            ++sequence.completed;
        }
        return true;
    }

    // Every line was spoken and acknowledged. A role list that still owes its final display shows it once and reports
    // it through the ledger while the output reservation is kept; only then does the sequence end as spoken.
    void RequestHandler::finishSegments(const SegmentList& argList, const SegmentIdentity& argIdentity, const std::string& argListBody) {
        const auto& fences = argIdentity.fences;
        const auto& roleView = argList.roles;
        if (roleView && roleView->needsPresentation) {
            // Keep the output reservation until the exact final unvoiced display path and its bounded report settle.
            const auto shown = memberDialogue.presentProgressiveNarration(fences, argList.rid, argList.provenance, argList.speaker,
                DialogueTurnProtocol::dialogueProjection(roleView->segments), roleView->segments, true, memberProgressive->deadline, CAPTURE_WAIT);
            if (shown.unknown) {
                finishReply(fences, Presentation::UNKNOWN, {});
                endSegments(false, "playback_failed");
                return;
            }
            std::string reason;
            if (!shown.presented) { reason = shown.reason.empty() ? "INTERNAL_ERROR" : shown.reason; }
            bool reported = finishReply(fences, shown.presented ? Presentation::PRESENTED : Presentation::NOT_PRESENTED, reason);
            if (!shown.presented) {
                endSegments(false, "playback_failed");
                return;
            }
            if (!reported) {
                // A lost POST acknowledgement permits one read of stored state, never another display or speech attempt.
                const auto stored = getTurnResource(memberApiBase, HTTP_MAX_TIMEOUT, DialogueTurnProtocol::turnPath(fences.turnId));
                if (stored.tooLarge) {
                    memberLog.write("segments_response_too_large", fenceFields(fences) + " resource=turn limit_bytes=" +
                        std::to_string(MAX_TURN_RESPONSE_BYTES));
                    endSegments(false, "playback_failed");
                    return;
                }
                reported = stored.status == 200 && DialogueTurnProtocol::confirmsFinalDisplay(stored.body, argIdentity, argListBody, *roleView);
            }
            if (!reported || !memberContext.voiceCurrent(fences.contextRevision, fences.turnRevision)) {
                endSegments(false, "playback_failed");
                return;
            }
        }
        endSegments(true, {});
    }

    // Presents the next unspoken line under the retained voice claim, then hands its audio to the voice worker.
    // The exact job is retained before presentation, so an ending always carries the current line.
    void RequestHandler::presentNextSegment(const SegmentList& argList, std::uint32_t argLoadGeneration) {
        auto&       sequence = *memberProgressive;
        const auto& fences = sequence.item.fences;
        const auto& roleView = argList.roles;
        const auto& line = argList.lines[sequence.completed];
        VoiceJob    job;
        job.fences = fences;
        job.clientId = sequence.item.clientId;
        job.loadGeneration = argLoadGeneration;
        job.rid = argList.rid;
        job.provenance = argList.provenance;
        job.speech = line.meta;
        job.deadline = sequence.deadline;
        job.progressive = true;
        if (memberVoice->seen(job.speech.speechId)) {
            endSegments(false, "playback_failed");
            return;
        }
        // The unit's validated text is what was synthesized: dialogue only for text-only narration, every
        // ordered role for voiced narration, which stays eligible only when all of this unit's roles are dialogue.
        bool unitAllDialogue = true;
        if (roleView && roleView->format == "narration_voice_v1") {
            const auto start = line.displayStart;
            const auto stop = start + line.segmentCount;
            unitAllDialogue = stop <= roleView->segments.size() && DialogueTurnProtocol::allDialogue(roleView->segments, start, stop);
        }
        if (!job.setSpokenText(line.text, unitAllDialogue)) {
            memberLog.write("segments_voice_text_unbounded", fenceFields(fences) + " speech_id=" + job.speech.speechId);
        }
        sequence.lastJob = std::make_shared<VoiceJob>(job);
        PresentOutcome outcome;
        if (roleView) {
            const auto end = line.displayStart + line.segmentCount;
            const std::vector<DisplaySegment> prefix(roleView->segments.begin(), roleView->segments.begin() + end);
            outcome = memberDialogue.presentProgressiveNarration(fences, argList.rid, job.provenance, argList.speaker,
                DialogueTurnProtocol::dialogueProjection(prefix), prefix, sequence.presented, sequence.deadline, CAPTURE_WAIT);
            if (outcome.unknown) {
                // This real audio unit was never dispatched; earlier spoken observations remain untouched.
                memberVoice->refuse(job, "playback_failed");
                finishReply(fences, Presentation::UNKNOWN, {});
                endSegments(false, "playback_failed");
                return;
            }
        } else if (sequence.presented) {
            outcome = memberDialogue.presentSegment(fences, argList.rid, job.provenance, argList.speaker, line.text, sequence.deadline, CAPTURE_WAIT);
        } else {
            outcome = memberDialogue.presentVoicedTurn(fences, argList.rid, job.provenance, argList.speaker, line.text, sequence.deadline, CAPTURE_WAIT);
        }
        if (!outcome.presented && !outcome.unknown) {
            memberVoice->refuse(job, voiceRefusalReason(outcome.reason));
            endSegments(false, voiceRefusalReason(outcome.reason));
            return;
        }
        sequence.presented = true;
        sequence.ticket = memberVoice->dispatch(std::move(job));
        if (!sequence.ticket) {
            endSegments(false, "playback_failed");
        }
    }

    // Posts a presented or not_presented outcome within its own report budget,
    // independent of the turn deadline.
    bool RequestHandler::reportPresentation(const TurnFences& argFences, bool argPresented, const std::string& argReason) {
        const auto report = DialogueTurnProtocol::presentationReport(argFences, argPresented, argReason);
        return postWithRetry(memberApiBase, memberLog, memberStopping, report.path, report.body,
            std::chrono::steady_clock::now() + PRESENTATION_REPORT_BUDGET, "turn_presentation", report.summary,
            [&](const std::string& argAck) { return DialogueTurnProtocol::acknowledgesPresentation(argAck, argFences, report.body); }, true).acknowledged;
    }

    // After a context revision change, clears the ledger and raises the floor to the newest
    // turn it held, so none of those turns can be presented again.
    void RequestHandler::ledgerSync() {
        const auto current = memberContext.revision();
        if (current == memberLedgerContext) {
            return;
        }
        for (const auto& entry : memberLedger) {
            memberLedgerFloor = (std::max)(memberLedgerFloor, entry.fences.turnRevision);
        }
        memberLedger.clear();
        memberLedgerContext = current;
    }

    // Finds the ledger entry for a turn ID, or nullptr.
    const RequestHandler::LedgerEntry* RequestHandler::ledgerFind(const std::string& argTurnId) const {
        const auto it = std::find_if(memberLedger.begin(), memberLedger.end(), [&](const LedgerEntry& argEntry) { return argEntry.fences.turnId == argTurnId; });
        return it != memberLedger.end() ? &*it : nullptr;
    }

    // Records the outcome in the bounded ledger, raising the floor when an entry is evicted,
    // and reports it unless the outcome is unknown.
    bool RequestHandler::finishReply(const TurnFences& argFences, Presentation argOutcome, const std::string& argReason) {
        memberLedger.push_back({ argFences, argOutcome, argReason });
        if (memberLedger.size() > LEDGER_ENTRIES) {
            memberLedgerFloor = (std::max)(memberLedgerFloor, memberLedger.front().fences.turnRevision);
            memberLedger.pop_front();
        }
        if (argOutcome != Presentation::UNKNOWN) {
            return reportPresentation(argFences, argOutcome == Presentation::PRESENTED, argReason);
        }
        return false;
    }

    // ----- S37: native actions -----

    // Confirm captured physical identities before dialogue or capability registration.
    std::optional<std::vector<std::string>> RequestHandler::approveActors(const ContextSnapshot& argContext, const std::string& argActors,
        const std::string& argRequestId, std::chrono::steady_clock::time_point argDeadline) {
        // Reuse the bounded registration lane and HTTP retry budget. Approval never means a game action ran.
        const auto current = [&]() {
            const auto now = memberContext.snapshot();
            return !memberStopping && now.ready && now.clientId == argContext.clientId && now.revision == argContext.revision
                && now.loadGeneration == argContext.loadGeneration;
        };
        if (!current() || std::chrono::steady_clock::now() >= argDeadline) {
            return std::nullopt;
        }
        auto actors = parseBoundedJson(argActors);
        if (!actors.is_array() || actors.empty() || actors.size() > 32) {
            return std::nullopt;
        }
        for (auto& actor : actors) {
            if (!actor.is_object() || !actor.contains("plugin") || !actor["plugin"].is_string()) {
                return std::nullopt;
            }
            auto plugin = actor["plugin"].get<std::string>();
            std::transform(plugin.begin(), plugin.end(), plugin.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            actor["plugin"] = plugin;
        }
        const json request = {{"request_id", argRequestId}, {"game_instance_id", memberContext.instanceId()},
            {"client_id", argContext.clientId}, {"context_revision", argContext.revision}, {"load_generation", argContext.loadGeneration},
            {"operation", "discover"}, {"actors", actors}};
        std::vector<std::string> approved;
        const auto result = postWithRetry(memberApiBase, memberLog, memberStopping, "/api/v1/game/characters/activation", dumpJson(request),
            argDeadline, "actor_activation", "request_id=" + argRequestId, [&](const std::string& argAck) {
                const auto ack = parseBoundedJson(argAck);
                if (!ack.is_object() || !ack.contains("actors") || !ack["actors"].is_array() || ack["actors"].size() != actors.size()) {
                    return false;
                }
                for (const auto* key : {"request_id", "game_instance_id", "client_id", "context_revision", "load_generation"}) {
                    if (!ack.contains(key) || ack[key] != request[key]) {
                        return false;
                    }
                }
                std::vector<std::string> seen;
                for (const auto& actor : ack["actors"]) {
                    if (!actor.is_object() || !actor.contains("approved") || !actor["approved"].is_boolean()
                        || !actor.contains("rid") || !actor["rid"].is_string()) {
                        return false;
                    }
                    if (!actor.contains("revision") || !actor["revision"].is_number_unsigned() || actor["revision"].get<std::uint64_t>() == 0
                        || !actor.contains("preference") || !actor.contains("reason")
                        || (actor["approved"].get<bool>() && (actor["reason"] != "approved"
                            || (actor["preference"] != "automatic" && actor["preference"] != "always_enabled")))
                        || (!actor["approved"].get<bool>() && (actor["reason"] != "excluded" || actor["preference"] != "excluded"))) {
                        return false;
                    }
                    const auto rid = actor["rid"].get<std::string>();
                    if (std::find(seen.begin(), seen.end(), rid) != seen.end()) {
                        return false;
                    }
                    const auto match = std::find_if(actors.begin(), actors.end(), [&](const json& sent) {
                        return sent["rid"] == actor["rid"] && actor.contains("plugin") && sent["plugin"] == actor["plugin"]
                            && actor.contains("local_form_id") && sent["local_form_id"] == actor["local_form_id"];
                    });
                    if (match == actors.end()) {
                        return false;
                    }
                    seen.push_back(rid);
                    if (actor["approved"].get<bool>()) {
                        approved.push_back(rid);
                    }
                }
                return true;
            });
        if (!result.acknowledged || !current() || std::chrono::steady_clock::now() >= argDeadline) {
            return std::nullopt;
        }
        return approved;
    }

    // Runs once per exact context the server accepted, and only while that context is still
    // the local one before and after the adapter's capture. Bindings the server would refuse
    // are left out one by one with a logged reason. A capture the game thread did not run in
    // time, and a post lost in transport or answered with a 5xx, are tried once more while
    // the context is still current; a retried post sends the same bytes, which the server
    // answers as a duplicate if the first one was stored. Any other failure, or a second one,
    // leaves this context unregistered, so none of its actions is claimed, and the next
    // accepted context registers again. Only a response that maps every sent binding to its
    // own character ID is kept for checking claims.
    void RequestHandler::registerActions(const ContextSnapshot& argContext) {
        const std::string fields = "context_revision=" + std::to_string(argContext.revision) + " load_generation=" + std::to_string(argContext.loadGeneration);
        if (memberRegisterAttempt.clientId == argContext.clientId && memberRegisterAttempt.revision == argContext.revision) {
            memberLog.write("action_register_skipped", fields + " reason=already_attempted");
            return;
        }
        memberRegisterAttempt = { argContext.clientId, argContext.revision, argContext.loadGeneration };
        const auto stillCurrent = [this, &argContext]() {
            const auto now = memberContext.snapshot();
            return now.ready && now.instanceId == argContext.instanceId && now.clientId == argContext.clientId && now.revision == argContext.revision &&
                   now.loadGeneration == argContext.loadGeneration;
        };
        if (!stillCurrent()) {
            memberLog.write("action_register_skipped", fields + " reason=context_changed");
            return;
        }

        std::vector<std::string> capabilities;
        BindingCapture           capture;
        for (int attempt = 1;; ++attempt) {
            try {
                capabilities = memberActions->capabilities();
                capture = memberActions->captureBindings(argContext.loadGeneration, BINDING_CAPTURE_WAIT);
            } catch (...) {
                memberLog.writeFailure("action_register_capture_error", fields, {}, std::current_exception());
                capture = {};
                capture.errorCode = "INTERNAL_ERROR";
            }
            // Only a game thread that did not run the capture in time is worth one more try.
            if (capture.errorCode != "CAPTURE_TIMEOUT" || attempt >= MAX_REGISTER_ATTEMPTS || memberStopping || !stillCurrent()) {
                break;
            }
            memberLog.write("action_register_capture_retry", fields + " attempt=" + std::to_string(attempt));
        }
        if (!capture.errorCode.empty()) {
            memberLog.write("action_register_skipped", fields + " reason=capture_failed error_code=" + escapeControls(capture.errorCode));
            return;
        }
        auto registration = ActionProtocol::buildRegistration(argContext, capabilities, capture.bindings);
        for (const auto& dropped : registration.dropped) {
            memberLog.write("action_registration_dropped", fields + " " + dropped);
        }
        const std::string counts = " capabilities=" + std::to_string(registration.capabilities.size()) + " bindings=" +
                                   std::to_string(registration.bindings.size()) + " dropped=" + std::to_string(registration.droppedCount);
        if (registration.body.empty()) {
            memberLog.write("action_register_skipped", fields + " reason=" + (registration.capabilities.empty() ? "no_capabilities" : "no_bindings") + counts);
            return;
        }
        // The capture ran on the game thread; the context may have moved meanwhile.
        if (!stillCurrent()) {
            memberLog.write("action_register_skipped", fields + " reason=context_changed");
            return;
        }

        const auto submitted = parseBoundedJson(registration.body);
        const auto approved = approveActors(argContext, dumpJson(submitted["bindings"]),
            "actions_" + argContext.clientId + "_" + std::to_string(argContext.revision),
            std::chrono::steady_clock::now() + std::chrono::seconds(5));
        if (!approved || !stillCurrent()) {
            memberLog.write("action_register_skipped", fields + " reason=activation_unconfirmed");
            return;
        }
        capture.bindings.erase(std::remove_if(capture.bindings.begin(), capture.bindings.end(), [&](const ActionBinding& binding) {
            return std::find(approved->begin(), approved->end(), formIdHex(binding.rid)) == approved->end();
        }), capture.bindings.end());
        registration = ActionProtocol::buildRegistration(argContext, capabilities, capture.bindings);
        if (registration.body.empty()) {
            memberLog.write("action_register_skipped", fields + " reason=no_approved_bindings");
            return;
        }
        for (int attempt = 1;; ++attempt) {
            const std::string attemptField = " attempt=" + std::to_string(attempt);
            auto              client = makeApiClient(memberApiBase, HTTP_MAX_TIMEOUT);
            const auto        response = client.Post(ActionProtocol::REGISTER_PATH, registration.body, "application/json");
            if (response && (response->status < 500 || response->status > 599)) {
                auto read = ActionProtocol::parseRegistrationResponse(response->status, response->body, registration.bindings);
                if (!read.accepted) {
                    memberLog.write("action_register_refused", fields + attemptField + " http_status=" + std::to_string(response->status) +
                                                                   " error_code=" + read.errorCode);
                    return;
                }
                memberRegistered = memberRegisterAttempt;
                memberRegistered.bindings = std::move(read.bindings);
                memberHasRegistration = true;
                memberLog.write("action_registered", fields + counts + attemptField + (read.duplicate ? " duplicate=1" : " duplicate=0"));
                return;
            }
            const std::string failure = response ? " http_status=" + std::to_string(response->status) + " error_code=" +
                                                       ActionProtocol::parseRegistrationResponse(response->status, response->body, {}).errorCode
                                                 : " error=" + httplib::to_string(response.error());
            if (attempt >= MAX_REGISTER_ATTEMPTS || memberStopping || !stillCurrent()) {
                memberLog.write("action_register_failed", fields + attemptField + failure);
                return;
            }
            memberLog.write("action_register_retry", fields + attemptField + failure);
            std::this_thread::sleep_for(RESULT_POST_BACKOFF);
        }
    }

    // Handles action.ready on the worker. The notification must match the exact current
    // context the server registered, and the per-load ledger must admit it, before the one
    // claim is sent. A claim that is lost, refused or malformed is final: it is never retried
    // and the action is never run. The local deadline starts from the steady clock read just
    // before the claim is sent, because the server stamps claimed_at while handling it.
    void RequestHandler::handleActionReady(const ActionReady& argReady) {
        const std::string idField = "action_id=" + argReady.actionId + " context_revision=" + std::to_string(argReady.contextRevision) +
                                    " load_generation=" + std::to_string(argReady.loadGeneration);
        const auto        reject = [&](const std::string& argReason) {
            memberLog.write("action_rejected", idField + " reason=" + argReason);
        };
        const auto context = memberContext.snapshot();
        const auto stale = ActionProtocol::checkReadyContext(argReady, context);
        if (!stale.empty()) {
            reject(stale);
            return;
        }
        if (!memberHasRegistration || memberRegistered.clientId != context.clientId || memberRegistered.revision != context.revision ||
            memberRegistered.loadGeneration != context.loadGeneration) {
            reject("not_registered");
            return;
        }
        if (!memberActionLedger.syncLoad(context.loadGeneration)) {
            reject("load_went_back");
            return;
        }
        switch (memberActionLedger.admit(argReady, std::chrono::steady_clock::now())) {
        case LedgerAdmission::ADMITTED:
            break;
        case LedgerAdmission::ALREADY_SEEN:
            memberLog.write("action_duplicate_ignored", idField);
            return;
        case LedgerAdmission::WRONG_LOAD:
            reject("load_changed");
            return;
        case LedgerAdmission::SATURATED:
            reject("ledger_full");
            return;
        }
        if (memberStopping || !memberActionLedger.beginClaim(argReady.actionId)) {
            reject(memberStopping ? "worker_stopping" : "claim_not_allowed");
            memberActionLedger.finish(argReady.actionId, std::chrono::steady_clock::now());
            return;
        }
        // From here on every exit, an exception included, finishes the entry exactly once.
        const LedgerFinish finishEntry(memberActionLedger, argReady.actionId);

        const auto request = ActionProtocol::makeClaimRequest(argReady, context);
        memberLog.write("action_claim_sending", idField);
        const auto claimSent = std::chrono::steady_clock::now();
        auto       client = makeApiClient(memberApiBase, HTTP_MAX_TIMEOUT);
        const auto response = client.Post(ActionProtocol::claimPath(argReady.actionId), ActionProtocol::claimBody(request), "application/json");
        if (!response) {
            // The server may have claimed it; without the response the action is unknown and the server times it out.
            memberLog.write("action_claim_lost", idField + " error=" + httplib::to_string(response.error()));
            return;
        }
        const auto claim = ActionProtocol::parseClaimResponse(response->status, response->body, request);
        if (claim.status != ClaimStatus::CLAIMED) {
            memberLog.write(claim.status == ClaimStatus::REFUSED ? "action_claim_refused" : "action_claim_invalid",
                idField + " http_status=" + std::to_string(response->status) + " error_code=" + claim.errorCode);
            return;
        }
        const auto resultDeadline = claimSent + std::chrono::milliseconds(claim.claim.resultBudgetMs);
        const auto startDeadline = resultDeadline - ACTION_RESULT_RESERVE;
        memberLog.write("action_claimed", ActionProtocol::logFields(claim.claim));
        // Only an action this worker is claiming may run; anything else means the ledger and
        // the claim disagree, so it is left to the server's result timeout. The ledger keeps the
        // entry until after the local result deadline, as ActionLedger::recordClaimed() states.
        if (!memberActionLedger.recordClaimed(argReady.actionId, resultDeadline)) {
            memberLog.write("action_not_run", ActionProtocol::logFields(claim.claim) + " reason=ledger_state reported=0");
            return;
        }
        runClaimedAction(claim.claim, context, startDeadline, resultDeadline);
    }

    // The claim was valid only for the context it was sent in, so that context is checked
    // again after the response. Another client or load: the server fences any result, so
    // nothing is run or posted. Same client and load but a moved revision or lost readiness:
    // the action is not run, and that known outcome is reported, because the server accepts
    // a claimed action's result across revisions. A passed start deadline or a stopping
    // worker leaves the action unrun and unreported. The claimed character IDs and rids must
    // match the bindings the server confirmed for this context, or the action is not run and
    // that is reported. The adapter gets the expected client, revision, load and registered
    // bindings to re-check on the game thread, a wait that never passes the start deadline
    // and the stop flag. Only the adapter's known outcomes are reported.
    void RequestHandler::runClaimedAction(const ActionClaim& argClaim, const ContextSnapshot& argClaimedIn,
        std::chrono::steady_clock::time_point argStartDeadline, std::chrono::steady_clock::time_point argResultDeadline) {
        const auto fields = ActionProtocol::logFields(argClaim);
        const auto now = memberContext.snapshot();
        if (now.clientId != argClaimedIn.clientId || now.loadGeneration != argClaimedIn.loadGeneration) {
            memberLog.write("action_not_run", fields + " reason=" + (now.clientId != argClaimedIn.clientId ? "client_changed" : "load_changed") + " reported=0");
            return;
        }
        if (!now.ready || now.revision != argClaimedIn.revision) {
            memberLog.write("action_not_run", fields + " reason=context_changed report=attempt");
            reportActionResult(argClaim, { false, "CONTEXT_CHANGED", "the game context changed before the action started" }, argResultDeadline);
            return;
        }
        if (std::chrono::steady_clock::now() >= argStartDeadline || memberStopping) {
            memberLog.write("action_not_run", fields + " reason=" + (memberStopping ? "worker_stopping" : "deadline_passed") + " reported=0");
            return;
        }

        // memberRegistered is the registration handleActionReady() required for exactly this
        // claimed-in context; only this worker changes it, so it cannot have moved since.
        ActionCommand command{ argClaim.actionId, argClaim.clientId, argClaim.contextRevision, argClaim.loadGeneration, argClaim.request, {}, {} };
        const auto    mismatch = ActionProtocol::matchClaimBindings(argClaim, memberRegistered.bindings, command.actor, command.target);
        if (!mismatch.empty()) {
            memberLog.write("action_not_run", fields + " reason=" + mismatch + " report=attempt");
            reportActionResult(argClaim, { false, "BINDING_MISMATCH", "the claimed NPCs do not match the bindings registered for this context" },
                argResultDeadline);
            return;
        }

        const auto      startWindow = std::chrono::duration_cast<std::chrono::milliseconds>(argStartDeadline - std::chrono::steady_clock::now());
        const auto      wait = (std::max)(std::chrono::milliseconds(1), (std::min)(std::chrono::milliseconds(ACTION_EXECUTE_WAIT), startWindow));
        const auto      started = std::chrono::steady_clock::now();
        ActionExecution execution;
        try {
            execution = memberActions->execute(command, argStartDeadline, wait, memberActionStop);
        } catch (...) {
            // It may have started on the game thread, so the outcome is unknown.
            memberLog.writeFailure("action_execute_error", fields, {}, std::current_exception());
            execution = {};
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
        const auto timing = " wait_ms=" + std::to_string(wait.count()) + " execute_ms=" + std::to_string(elapsed);
        if (execution.status == ExecutionStatus::UNKNOWN) {
            memberLog.write("action_outcome_unknown", fields + timing + " reported=0");
            return;
        }
        const bool completed = execution.status == ExecutionStatus::COMPLETED;
        memberLog.write("action_executed", fields + timing + " status=" + (completed ? "completed" : "failed") +
                                               (execution.code.empty() ? std::string() : " error_code=" + escapeControls(execution.code)));
        reportActionResult(argClaim, { completed, execution.code, execution.message }, argResultDeadline);
    }

    // One POST, never retried: a lost or refused report leaves the action to the server's
    // result timeout (outcome_unknown). The client and load are checked again first, because
    // the server fences a result from any other client or load. The body quotes the claim
    // token, so it is never logged.
    void RequestHandler::reportActionResult(const ActionClaim& argClaim, const ActionOutcome& argOutcome, std::chrono::steady_clock::time_point argResultDeadline) {
        const auto fields = ActionProtocol::logFields(argClaim) + " status=" + (argOutcome.completed ? "completed" : "failed");
        const auto now = memberContext.snapshot();
        if (now.clientId != argClaim.clientId || now.loadGeneration != argClaim.loadGeneration) {
            memberLog.write("action_result_skipped", fields + " reason=" + (now.clientId != argClaim.clientId ? "client_changed" : "load_changed") +
                                                         " reported=0");
            return;
        }
        const auto built = ActionProtocol::buildResultBody(argClaim, argOutcome);
        if (!built.errorCode.empty()) {
            memberLog.write("action_result_invalid", fields + " reason=" + built.errorCode);
            return;
        }
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(argResultDeadline - std::chrono::steady_clock::now());
        if (left < MIN_POST_ATTEMPT) {
            memberLog.write("action_result_dropped", fields + " reason=deadline_passed");
            return;
        }
        auto       client = makeApiClient(memberApiBase, (std::min)(std::chrono::milliseconds(HTTP_MAX_TIMEOUT), left));
        const auto response = client.Post(ActionProtocol::RESULT_PATH, built.body, "application/json");
        if (!response) {
            memberLog.write("action_result_post_failed", fields + " error=" + httplib::to_string(response.error()));
            return;
        }
        if (ActionProtocol::resultAcknowledged(response->status, response->body, argClaim.actionId, argOutcome.completed)) {
            memberLog.write("action_result_posted", fields);
        } else if (response->status == 200) {
            memberLog.write("action_result_ack_mismatch", fields);
        } else {
            memberLog.write("action_result_refused", fields + " http_status=" + std::to_string(response->status) + " error_code=" +
                                                          ActionProtocol::resultRefusal(response->body));
        }
    }
}
