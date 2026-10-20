// Implements RequestHandler: validates server notifications, keeps the local turn
// fences and runs the request worker that fetches stored requests and dialogue
// turns, captures game data, presents replies and posts each outcome with bounded retries.

#include "requests.h"

#include "json_http.h"
#include "voice.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <system_error>
#include <thread>

namespace chim {
    namespace {
        using json = nlohmann::json;

        // Every HTTP exchange is bounded: TCP connect, each read/write, the
        // whole request (max timeout) and the response body size. These waits
        // happen on the request worker, never on the receive thread.
        constexpr auto        HTTP_CONNECT_TIMEOUT = std::chrono::seconds(2);
        constexpr auto        HTTP_IO_TIMEOUT = std::chrono::seconds(2);
        constexpr auto        HTTP_MAX_TIMEOUT = std::chrono::milliseconds(3000);
        constexpr std::size_t MAX_RESPONSE_BYTES = 16384;
        constexpr auto        CAPTURE_WAIT = std::chrono::milliseconds(2000);
        // A query needs time for capture plus the result POST; with less left it is treated as expired.
        constexpr long long   MIN_QUERY_BUDGET_MS = 500;
        // The server's TTL limit (300 s); a larger expires_in_ms is refused as malformed.
        constexpr long long   MAX_QUERY_BUDGET_MS = 300000;
        // The one captured result body may be posted at most this many times, all
        // within the local deadline, when no valid acknowledgement arrives.
        constexpr int         MAX_RESULT_POSTS = 3;
        constexpr auto        RESULT_POST_BACKOFF = std::chrono::milliseconds(250);
        constexpr auto        MIN_POST_ATTEMPT = std::chrono::milliseconds(200);
        // A presentation observation is reported within its own budget, independent of the turn deadline.
        constexpr auto        PRESENTATION_REPORT_BUDGET = std::chrono::milliseconds(7000);
        constexpr std::size_t RECENT_IDS = 64;
        constexpr std::size_t LEDGER_ENTRIES = 32;
        constexpr std::size_t MAX_QUEUED_WORK = 8;
        constexpr auto        SCHEMA = "chim.request/1";
        constexpr auto        TURN_SCHEMA = "chim.dialogue_turn/1";
        constexpr auto        KIND_DIAGNOSTIC = "diagnostic.result";
        constexpr auto        KIND_PLAYER_LOCATION = "game.player_location";
        constexpr std::uint64_t MAX_REVISION = 9007199254740991ULL;
        constexpr std::size_t MAX_REPLY_BYTES = 2048;
        constexpr std::size_t MAX_NAME_BYTES = 1024;

        // A URL authority (host and optional port) limited to the characters a host name or IP literal uses.
        bool validAuthority(std::string_view argAuthority) {
            if (argAuthority.empty() || argAuthority.size() > 255) {
                return false;
            }
            return std::all_of(argAuthority.begin(), argAuthority.end(), [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                       c == '.' || c == '-' || c == ':' || c == '[' || c == ']';
            });
        }

        // Returns a string member, or nullptr when it is missing or not a string.
        const std::string* stringMember(const json& argObject, const char* argKey) {
            const auto it = argObject.find(argKey);
            return it != argObject.end() && it->is_string() ? &it->get_ref<const std::string&>() : nullptr;
        }

        // Unsigned integer member in [1, MAX_REVISION], or 0.
        std::uint64_t revisionMember(const json& argObject, const char* argKey) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end() || !it->is_number_integer()) {
                return 0;
            }
            if (it->is_number_unsigned()) {
                const auto value = it->get<std::uint64_t>();
                return value <= MAX_REVISION ? value : 0;
            }
            const auto value = it->get<std::int64_t>();
            return value >= 1 && static_cast<std::uint64_t>(value) <= MAX_REVISION ? static_cast<std::uint64_t>(value) : 0;
        }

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

        // An integer member in [0, UINT32_MAX] (load generations start at 0).
        bool uint32Member(const json& argObject, const char* argKey, std::uint32_t& argOut) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end() || !it->is_number_integer()) {
                return false;
            }
            if (it->is_number_unsigned()) {
                const auto value = it->get<std::uint64_t>();
                if (value > 0xFFFFFFFFULL) {
                    return false;
                }
                argOut = static_cast<std::uint32_t>(value);
                return true;
            }
            const auto value = it->get<std::int64_t>();
            if (value < 0 || value > 0xFFFFFFFFLL) {
                return false;
            }
            argOut = static_cast<std::uint32_t>(value);
            return true;
        }

        // expires_in_ms in [0, MAX_QUERY_BUDGET_MS], or -1. Range-checked in the
        // JSON value's native signedness before any signed conversion.
        long long expiryMember(const json& argDoc) {
            const auto expires = argDoc.find("expires_in_ms");
            if (expires == argDoc.end()) {
                return -1;
            }
            if (expires->is_number_unsigned()) {
                const auto value = expires->get<std::uint64_t>();
                return value <= static_cast<std::uint64_t>(MAX_QUERY_BUDGET_MS) ? static_cast<long long>(value) : -1;
            }
            if (expires->is_number_integer()) {
                const auto value = expires->get<std::int64_t>();
                return value >= 0 && value <= MAX_QUERY_BUDGET_MS ? value : -1;
            }
            return -1;
        }

        // A game instance ID is exactly 32 lowercase hex characters.
        bool validInstanceId(const std::string& argId) {
            return argId.size() == 32 && std::all_of(argId.begin(), argId.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            });
        }

        // Canonical 8 uppercase hex digits, not a dynamic FF reference.
        bool parseRid(const std::string& argText, std::uint32_t& argOut) {
            if (argText.size() != 8 || !std::all_of(argText.begin(), argText.end(), [](char c) {
                    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
                })) {
                return false;
            }
            argOut = static_cast<std::uint32_t>(std::stoul(argText, nullptr, 16));
            return (argOut >> 24) != 0xFF;
        }

        // A runtime form ID as 8 uppercase hex digits, as the server expects.
        std::string formIdHex(std::uint32_t argId) {
            char buffer[9]{};
            std::snprintf(buffer, sizeof(buffer), "%08X", argId);
            return buffer;
        }

        // The low 24 bits of a plugin-local form ID as 6 uppercase hex digits.
        std::string localIdHex(std::uint32_t argId) {
            char buffer[7]{};
            std::snprintf(buffer, sizeof(buffer), "%06X", argId & 0xFFFFFF);
            return buffer;
        }

        // A form as an object with "id" and "name"; a missing name is sent as null.
        json formJson(const FormRef& argForm) {
            return { { "id", formIdHex(argForm.id) }, { "name", argForm.name ? json(*argForm.name) : json(nullptr) } };
        }

        // An optional game string as JSON text, or null when absent.
        json optionalText(const std::optional<std::string>& argText) {
            return argText ? json(*argText) : json(nullptr);
        }

        // Statuses after which the same body may be posted again: the app or its proxy was unavailable.
        bool transientStatus(int argStatus) {
            return argStatus == 502 || argStatus == 503 || argStatus == 504;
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

        // The echoed turn of a 200 that accepted a submission for this turn ID
        // with the submitted fences, or nullptr.
        const json* acceptedTurn(const json& argAck, const TurnFences& argFences) {
            if (!argAck.is_object()) {
                return nullptr;
            }
            const auto accepted = argAck.find("accepted");
            if (accepted == argAck.end() || *accepted != true) {
                return nullptr;
            }
            const auto turn = argAck.find("turn");
            if (turn == argAck.end() || !turn->is_object()) {
                return nullptr;
            }
            const auto* turnId = stringMember(*turn, "turn_id");
            const auto* instanceId = stringMember(*turn, "game_instance_id");
            const bool  matches = turnId && instanceId && *turnId == argFences.turnId && *instanceId == argFences.instanceId &&
                                 revisionMember(*turn, "context_revision") == argFences.contextRevision &&
                                 revisionMember(*turn, "turn_revision") == argFences.turnRevision;
            return matches ? &*turn : nullptr;
        }

        // A snapshot acknowledgement must also echo the submitted client and the
        // stored snapshot (captured) or error (failed), compared as parsed JSON.
        bool acknowledgesSnapshot(const json& argAck, const TurnFences& argFences, const json& argSubmitted) {
            const auto* turn = acceptedTurn(argAck, argFences);
            if (!turn || !argSubmitted.is_object()) {
                return false;
            }
            const auto* clientId = stringMember(*turn, "client_id");
            const auto* submittedClient = stringMember(argSubmitted, "client_id");
            const auto* submittedStatus = stringMember(argSubmitted, "status");
            if (!clientId || !submittedClient || !submittedStatus || *clientId != *submittedClient) {
                return false;
            }
            const char* outcomeKey = *submittedStatus == "captured" ? "snapshot" : "error";
            const auto  stored = turn->find(outcomeKey);
            const auto  sent = argSubmitted.find(outcomeKey);
            return stored != turn->end() && sent != argSubmitted.end() && *stored == *sent;
        }

        // A presentation acknowledgement must echo the submitted outcome and
        // reason (null for "presented").
        bool acknowledgesPresentation(const json& argAck, const TurnFences& argFences, const json& argSubmitted) {
            const auto* turn = acceptedTurn(argAck, argFences);
            if (!turn || !argSubmitted.is_object()) {
                return false;
            }
            const auto presentation = turn->find("presentation");
            const auto sentOutcome = argSubmitted.find("outcome");
            if (presentation == turn->end() || !presentation->is_object() || sentOutcome == argSubmitted.end()) {
                return false;
            }
            const auto storedOutcome = presentation->find("outcome");
            const auto storedReason = presentation->find("reason");
            const auto sentReason = argSubmitted.find("reason");
            const json expectedReason = sentReason != argSubmitted.end() ? *sentReason : json(nullptr);
            return storedOutcome != presentation->end() && *storedOutcome == *sentOutcome && storedReason != presentation->end() &&
                   *storedReason == expectedReason;
        }

        // The not_presented reason for a turn that is no longer active.
        const char* turnStateReason(TurnState argState) {
            return argState == TurnState::SUPERSEDED ? "TURN_SUPERSEDED" : "CANCELLED";
        }

        // The turn's fences as log fields.
        std::string fenceFields(const TurnFences& argFences) {
            return "turn_id=" + argFences.turnId + " turn_revision=" + std::to_string(argFences.turnRevision) +
                   " context_revision=" + std::to_string(argFences.contextRevision);
        }
    }

    // Builds an HTTP client for the configured API base with every wait bounded (see json_http.h).
    httplib::Client makeApiClient(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout) {
        httplib::Client client(argApiBase);
        client.set_connection_timeout(HTTP_CONNECT_TIMEOUT);
        client.set_read_timeout(HTTP_IO_TIMEOUT);
        client.set_write_timeout(HTTP_IO_TIMEOUT);
        client.set_max_timeout(argMaxTimeout);
        client.set_payload_max_length(MAX_RESPONSE_BYTES);
        client.set_keep_alive(false);
        client.set_follow_location(false);
        return client;
    }

    // Serializes JSON, replacing invalid UTF-8 from game strings instead of throwing.
    std::string dumpJson(const json& argValue) {
        return argValue.dump(-1, ' ', false, json::error_handler_t::replace);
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

    // Derives the HTTP API base from the WebSocket URL's host and port; empty unless it is a plain ws:// URL.
    std::string apiBaseFromWsUrl(std::string_view argWsUrl) {
        constexpr std::string_view scheme = "ws://";
        if (argWsUrl.substr(0, scheme.size()) != scheme) {
            return {};
        }
        const auto rest = argWsUrl.substr(scheme.size());
        const auto authority = rest.substr(0, rest.find('/'));
        return validAuthority(authority) ? "http://" + std::string(authority) : std::string();
    }

    // Accepts only "http://host[:port]" with an optional trailing slash, returned without the slash.
    std::string validateApiBase(std::string_view argApiUrl) {
        constexpr std::string_view scheme = "http://";
        if (argApiUrl.substr(0, scheme.size()) != scheme) {
            return {};
        }
        auto authority = argApiUrl.substr(scheme.size());
        if (!authority.empty() && authority.back() == '/') {
            authority.remove_suffix(1);
        }
        return validAuthority(authority) ? "http://" + std::string(authority) : std::string();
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
        try {
            // The thread entry catches any exception escaping run(); recovery can still
            // terminate in MSVC Debug builds (see abandonAfterAbort). An
            // aborted worker closes enqueue() and drops the work it still held.
            memberWorker = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    memberStopping = true;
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
        memberQueueCv.notify_all();
        memberWorker.join();
        memberLog.write("request_worker_stopped");
    }

    // Adds work to the bounded queue and wakes the worker. When the worker is stopping or
    // aborted, or the queue is full, the new item is dropped with a log line.
    void RequestHandler::enqueue(WorkItem argItem) {
        bool stopping = false;
        {
            std::lock_guard lock(memberQueueMutex);
            stopping = memberStopping;
            if (!stopping && memberQueue.size() < MAX_QUEUED_WORK) {
                memberQueue.push_back(std::move(argItem));
                memberQueueCv.notify_one();
                return;
            }
        }
        if (stopping) {
            memberLog.write("work_rejected", "id=" + argItem.id + " reason=worker_stopped");
            return;
        }
        memberLog.write("work_queue_full", "id=" + argItem.id + " queued=" + std::to_string(MAX_QUEUED_WORK));
    }

    // Worker loop: waits for work and runs one item at a time, logging any
    // exception, standard or not, so one bad item never stops the worker.
    void RequestHandler::run() {
        while (true) {
            WorkItem item;
            {
                std::unique_lock lock(memberQueueMutex);
                memberQueueCv.wait(lock, [this]() { return memberStopping.load() || !memberQueue.empty(); });
                if (memberStopping) {
                    return;
                }
                item = std::move(memberQueue.front());
                memberQueue.pop_front();
            }
            try {
                process(item);
            } catch (...) {
                memberLog.writeFailure("request_handler_error", "id=", item.id, std::current_exception());
            }
        }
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
        if (*event != "dialogue.turn" && *event != "dialogue.cancel") {
            return;
        }

        TurnFences fences;
        const auto* turnId = stringMember(data, "turn_id");
        const auto* instanceId = stringMember(data, "game_instance_id");
        fences.contextRevision = revisionMember(data, "context_revision");
        fences.turnRevision = revisionMember(data, "turn_revision");
        if (!turnId || !validRequestId(*turnId) || !instanceId || !validInstanceId(*instanceId) || fences.contextRevision == 0 ||
            fences.turnRevision == 0) {
            memberLog.write("turn_rejected", "reason=malformed_notification");
            return;
        }
        fences.turnId = *turnId;
        fences.instanceId = *instanceId;
        const auto fields = fenceFields(fences);
        if (fences.instanceId != memberContext.instanceId()) {
            memberLog.write("turn_rejected", fields + " reason=wrong_game_instance");
            return;
        }

        if (*event == "dialogue.cancel") {
            memberContext.cancelTurn(fences.turnRevision);
            memberLog.write("turn_cancel_received", fields);
            return;
        }
        const auto* phase = stringMember(data, "phase");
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
        if (*phase == "reply") {
            enqueue({ WorkKind::TURN_REPLY, fences.turnId, argClientId, {}, fences });
            return;
        }
        memberLog.write("turn_rejected", fields + " reason=unknown_phase");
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

    // Posts one serialized body until it is acknowledged, refused or out of attempts.
    // Retries only after a transport error or a gateway status, waits RESULT_POST_BACKOFF
    // between attempts and never starts an attempt that cannot finish before argDeadline.
    template <class AckCheck>
    RequestHandler::PostOutcome RequestHandler::postWithRetry(const std::string& argPath, const std::string& argSerialized,
        std::chrono::steady_clock::time_point argDeadline, const std::string& argEvent, const std::string& argSummary, AckCheck argAcknowledges) {
        // Serialized once by the caller. A retry re-sends these exact bytes and
        // never captures or presents again; the server stores the first and
        // answers an identical repeat as a duplicate.
        for (int attempt = 1;; ++attempt) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(argDeadline - std::chrono::steady_clock::now());
            // A zero max timeout would mean unbounded in cpp-httplib, so at least 1 ms.
            auto       client = makeApiClient(memberApiBase, (std::max)(std::chrono::milliseconds(1), (std::min)(std::chrono::milliseconds(HTTP_MAX_TIMEOUT), left)));
            const auto response = client.Post(argPath, argSerialized, "application/json");
            const auto attemptField = " attempt=" + std::to_string(attempt);
            bool       retry = false;
            if (!response) {
                // Includes a lost acknowledgement: the server may already have stored it.
                memberLog.write(argEvent + "_post_failed", argSummary + attemptField + " error=" + httplib::to_string(response.error()));
                retry = true;
            } else if (response->status == 200) {
                const bool matched = argAcknowledges(parseBoundedJson(response->body));
                memberLog.write(argEvent + (matched ? "_posted" : "_ack_mismatch"), argSummary + attemptField + " http_status=200");
                return { matched, 200 };
            } else {
                memberLog.write(argEvent + "_refused", argSummary + attemptField + " http_status=" + std::to_string(response->status));
                retry = transientStatus(response->status);
                if (!retry) {
                    return { false, response->status };
                }
            }
            if (attempt >= MAX_RESULT_POSTS || argDeadline - std::chrono::steady_clock::now() < RESULT_POST_BACKOFF + MIN_POST_ATTEMPT) {
                memberLog.write(argEvent + "_unacknowledged", argSummary + attemptField);
                return { false, 0 };
            }
            std::this_thread::sleep_for(RESULT_POST_BACKOFF);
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
        postWithRetry("/api/v1/game/requests/" + argRequestId + "/result", serialized, argLocalDeadline, "query_result", summary,
            [&](const json& argAck) { return acknowledgesResult(argAck, argRequestId, submitted); });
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
        auto       client = makeApiClient(memberApiBase, HTTP_MAX_TIMEOUT);
        const auto response = client.Get("/api/v1/dialogue/turns/" + fences.turnId);
        if (!response || response->status != 200) {
            memberLog.write("turn_fetch_failed", fields + (response ? " http_status=" + std::to_string(response->status) : " error=" + httplib::to_string(response.error())));
            return;
        }
        const auto doc = parseBoundedJson(response->body);
        const auto reject = [&](const std::string& argReason) {
            memberLog.write("turn_rejected", fields + " reason=" + argReason);
        };
        if (!doc.is_object()) {
            reject("malformed_json");
            return;
        }
        const auto* schema = stringMember(doc, "schema");
        const auto* turnId = stringMember(doc, "turn_id");
        const auto* status = stringMember(doc, "status");
        const auto* instanceId = stringMember(doc, "game_instance_id");
        const auto* target = stringMember(doc, "client_id");
        const auto* ridText = stringMember(doc, "target_rid");
        if (!schema || *schema != TURN_SCHEMA || !turnId || *turnId != fences.turnId || !status || !instanceId || !target || !ridText) {
            reject("malformed_envelope");
            return;
        }
        if (*instanceId != fences.instanceId || revisionMember(doc, "context_revision") != fences.contextRevision ||
            revisionMember(doc, "turn_revision") != fences.turnRevision) {
            reject("fence_mismatch");
            return;
        }
        if (argItem.clientId.empty() || *target != argItem.clientId) {
            reject("wrong_target");
            return;
        }
        if (*status != "capture_pending") {
            reject("not_capture_pending status=" + escapeControls(*status));
            return;
        }
        std::uint32_t rid = 0;
        if (!parseRid(*ridText, rid)) {
            reject("invalid_target_rid");
            return;
        }
        const auto expiresMs = expiryMember(doc);
        if (expiresMs < 0) {
            reject("invalid_expiry");
            return;
        }
        const auto localDeadline = fetchStart + std::chrono::milliseconds(expiresMs);
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(localDeadline - std::chrono::steady_clock::now());
        if (remaining < std::chrono::milliseconds(MIN_QUERY_BUDGET_MS)) {
            reject("expired");
            return;
        }

        SnapshotOutcome outcome;
        try {
            outcome = memberDialogue.captureTurn(fences, rid, (std::min)(std::chrono::milliseconds(CAPTURE_WAIT), remaining - std::chrono::milliseconds(MIN_QUERY_BUDGET_MS / 2)));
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

        json body = {
            { "client_id", argItem.clientId },
            { "game_instance_id", fences.instanceId },
            { "context_revision", fences.contextRevision },
            { "turn_revision", fences.turnRevision },
        };
        std::string summary = fields;
        if (outcome.errorCode.empty()) {
            const auto& s = outcome.snapshot;
            body["status"] = "captured";
            body["snapshot"] = {
                { "target", {
                                { "rid", formIdHex(s.rid) },
                                { "plugin", s.provenance.plugin },
                                { "local_form_id", localIdHex(s.provenance.localFormId) },
                                { "name", optionalText(s.name) },
                                { "race", optionalText(s.race) },
                                { "sex", optionalText(s.sex) },
                                { "distance", std::isfinite(s.distance) ? s.distance : 0.0f },
                            } },
                { "player", { { "name", optionalText(s.playerName) } } },
                { "location", {
                                  { "cell", { { "id", formIdHex(s.cell.id) }, { "name", optionalText(s.cell.name) }, { "interior", s.interior } } },
                                  { "location", s.location ? formJson(*s.location) : json(nullptr) },
                              } },
            };
            // Optional: absent (as in S6 snapshots) unless a valid editor ID was read.
            if (s.voiceType && validVoiceType(*s.voiceType)) {
                body["snapshot"]["target"]["voice_type"] = *s.voiceType;
            }
            summary += " status=captured plugin=" + escapeControls(s.provenance.plugin) + " local_form_id=" + localIdHex(s.provenance.localFormId);
        } else {
            body["status"] = "failed";
            body["error"] = { { "code", outcome.errorCode }, { "message", outcome.errorMessage } };
            summary += " status=failed error_code=" + outcome.errorCode;
        }
        const auto serialized = dumpJson(body);
        const auto submitted = parseBoundedJson(serialized);
        postWithRetry("/api/v1/game/dialogue/turns/" + fences.turnId + "/snapshot", serialized, localDeadline, "turn_snapshot", summary,
            [&](const json& argAck) { return acknowledgesSnapshot(argAck, fences, submitted); });
    }

    // Reply phase of a dialogue turn: checks the ledger and the local fences, fetches and
    // validates the reply and any speech metadata, then presents it once. A voiced reply
    // is handed to the voice player or refused with a reason, and every known outcome is
    // recorded in the ledger and reported.
    void RequestHandler::handleTurnReply(const WorkItem& argItem) {
        const auto& fences = argItem.fences;
        const auto  fields = fenceFields(fences);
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
        auto       client = makeApiClient(memberApiBase, HTTP_MAX_TIMEOUT);
        const auto response = client.Get("/api/v1/dialogue/turns/" + fences.turnId);
        if (!response || response->status != 200) {
            memberLog.write("turn_fetch_failed", fields + (response ? " http_status=" + std::to_string(response->status) : " error=" + httplib::to_string(response.error())));
            return;
        }
        const auto doc = parseBoundedJson(response->body);
        const auto reject = [&](const std::string& argReason) {
            memberLog.write("turn_reply_rejected", fields + " reason=" + argReason);
        };
        if (!doc.is_object()) {
            reject("malformed_json");
            return;
        }
        const auto* schema = stringMember(doc, "schema");
        const auto* turnId = stringMember(doc, "turn_id");
        const auto* status = stringMember(doc, "status");
        const auto* instanceId = stringMember(doc, "game_instance_id");
        const auto* ridText = stringMember(doc, "target_rid");
        if (!schema || *schema != TURN_SCHEMA || !turnId || *turnId != fences.turnId || !status || !instanceId || !ridText) {
            reject("malformed_envelope");
            return;
        }
        if (*instanceId != fences.instanceId || revisionMember(doc, "context_revision") != fences.contextRevision ||
            revisionMember(doc, "turn_revision") != fences.turnRevision) {
            reject("fence_mismatch");
            return;
        }
        const auto stored = doc.find("presentation");
        if (stored != doc.end() && !stored->is_null()) {
            // The server already holds an outcome this ledger does not: never present or report again.
            reject("presentation_already_recorded");
            return;
        }
        const auto reply = doc.find("reply");
        const bool hasReply = reply != doc.end() && reply->is_object();
        if (*status != "ready") {
            reject("not_ready status=" + escapeControls(*status));
            if (hasReply) {
                const char* reason = "EXPIRED";
                if (*status == "cancelled") {
                    reason = "CANCELLED";
                } else if (*status == "replaced") {
                    reason = "TURN_SUPERSEDED";
                } else if (*status == "stale") {
                    reason = "CONTEXT_CHANGED";
                }
                finishReply(fences, Presentation::NOT_PRESENTED, reason);
            }
            return;
        }
        const auto* speaker = hasReply ? stringMember(*reply, "speaker_name") : nullptr;
        const auto* text = hasReply ? stringMember(*reply, "text") : nullptr;
        const auto  targetIt = doc.find("target");
        const bool  hasTarget = targetIt != doc.end() && targetIt->is_object();
        const auto* plugin = hasTarget ? stringMember(*targetIt, "plugin") : nullptr;
        const auto* localHex = hasTarget ? stringMember(*targetIt, "local_form_id") : nullptr;
        std::uint32_t rid = 0;
        if (!speaker || !text || speaker->empty() || text->empty() || speaker->size() > MAX_NAME_BYTES || text->size() > MAX_REPLY_BYTES ||
            !plugin || plugin->empty() || !localHex || localHex->size() != 6 || !parseRid(*ridText, rid) ||
            !std::all_of(localHex->begin(), localHex->end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); })) {
            reject("malformed_reply");
            return;
        }
        const auto expiresMs = expiryMember(doc);
        if (expiresMs < 0) {
            reject("invalid_expiry");
            return;
        }
        const auto localDeadline = fetchStart + std::chrono::milliseconds(expiresMs);
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(localDeadline - std::chrono::steady_clock::now());
        if (remaining <= std::chrono::milliseconds(0)) {
            reject("EXPIRED");
            finishReply(fences, Presentation::NOT_PRESENTED, "EXPIRED");
            return;
        }
        const ReferenceProvenance expected{ *plugin, static_cast<std::uint32_t>(std::stoul(*localHex, nullptr, 16)) };

        // S7: a reply with reply.speech is also spoken. Its metadata, owner and
        // state are checked here, before anything is presented or downloaded.
        std::optional<VoiceJob> voice;
        const auto              speechIt = reply->find("speech");
        if (speechIt != reply->end() && !speechIt->is_null()) {
            VoiceJob job;
            if (!readSpeechMeta(*speechIt, job.speech)) {
                reject("malformed_speech");
                return;
            }
            const auto delivery = doc.find("speech_delivery");
            if (delivery != doc.end() && !delivery->is_null()) {
                reject("speech_already_recorded");
                return;
            }
            const auto*   owner = stringMember(doc, "client_id");
            std::uint32_t loadGeneration = 0;
            if (!owner || argItem.clientId.empty() || *owner != argItem.clientId) {
                reject("wrong_target");
                return;
            }
            if (!uint32Member(doc, "load_generation", loadGeneration)) {
                reject("malformed_speech");
                return;
            }
            if (!memberVoice) {
                // No voice player at all: a voiced reply is never shown as text
                // only, which would look like a silent success. (The plugin always
                // installs one; when its worker failed to start, dispatch reports
                // not_spoken instead.)
                memberLog.write("turn_voice_unavailable", fields + " speech_id=" + job.speech.speechId);
                reject("voice_unavailable");
                return;
            }
            if (memberVoice->seen(job.speech.speechId)) {
                reject("speech_duplicate");
                return;
            }
            job.fences = fences;
            job.clientId = *owner;
            job.loadGeneration = loadGeneration;
            job.rid = rid;
            job.provenance = expected;
            job.deadline = localDeadline;
            voice = std::move(job);
        }

        PresentOutcome outcome;
        try {
            const auto wait = (std::min)(std::chrono::milliseconds(CAPTURE_WAIT), remaining);
            outcome = voice ? memberDialogue.presentVoicedTurn(fences, rid, expected, *speaker, *text, localDeadline, wait)
                            : memberDialogue.presentTurn(fences, rid, expected, *speaker, *text, localDeadline, wait);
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
            memberLog.write("turn_presented", fields + " speaker=" + escapeControls(*speaker) + " text=" + escapeControls(*text));
            finishReply(fences, Presentation::PRESENTED, {});
        } else {
            memberLog.write("turn_not_presented", fields + " reason=" + outcome.reason);
            finishReply(fences, Presentation::NOT_PRESENTED, outcome.reason);
        }
    }

    // Posts a presented or not_presented outcome within its own report budget,
    // independent of the turn deadline.
    void RequestHandler::reportPresentation(const TurnFences& argFences, bool argPresented, const std::string& argReason) {
        json body = {
            { "game_instance_id", argFences.instanceId },
            { "context_revision", argFences.contextRevision },
            { "turn_revision", argFences.turnRevision },
            { "outcome", argPresented ? "presented" : "not_presented" },
        };
        if (!argPresented) {
            body["reason"] = argReason;
        }
        const auto summary = fenceFields(argFences) + " outcome=" + (argPresented ? "presented" : "not_presented") + (argPresented ? "" : " reason=" + argReason);
        const auto serialized = dumpJson(body);
        const auto submitted = parseBoundedJson(serialized);
        postWithRetry("/api/v1/game/dialogue/turns/" + argFences.turnId + "/presentation", serialized,
            std::chrono::steady_clock::now() + PRESENTATION_REPORT_BUDGET, "turn_presentation", summary,
            [&](const json& argAck) { return acknowledgesPresentation(argAck, argFences, submitted); });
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
    void RequestHandler::finishReply(const TurnFences& argFences, Presentation argOutcome, const std::string& argReason) {
        memberLedger.push_back({ argFences, argOutcome, argReason });
        if (memberLedger.size() > LEDGER_ENTRIES) {
            memberLedgerFloor = (std::max)(memberLedgerFloor, memberLedger.front().fences.turnRevision);
            memberLedger.pop_front();
        }
        if (argOutcome != Presentation::UNKNOWN) {
            reportPresentation(argFences, argOutcome == Presentation::PRESENTED, argReason);
        }
    }
}
