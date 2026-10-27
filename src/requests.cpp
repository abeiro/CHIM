// Implements RequestHandler: validates server notifications, keeps the local turn
// fences and runs the request worker that fetches stored requests and dialogue
// turns, captures game data, presents replies and posts each outcome with bounded retries.
// With an action adapter installed it also registers actions once per accepted context and
// claims each notified action exactly once.

#include "requests.h"

#include "features/actions/ActionSource.h"
#include "chat.h"
#include "core/ServerUrl.h"
#include "json_http.h"
#include "voice.h"

#include <algorithm>
#include <cmath>
#include <cctype>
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

        // Appends a turn body up to MAX_TURN_RESPONSE_BYTES and flags anything larger. The library reports its own
        // size refusal as the same read error as a dropped connection, so the size is counted here instead.
        httplib::ContentReceiver boundedBody(std::string& argBody, bool& argOverflow) {
            return [&argBody, &argOverflow](const char* argData, std::size_t argLength) {
                if (argLength > MAX_TURN_RESPONSE_BYTES - argBody.size()) {
                    argOverflow = true;
                    return false;
                }
                argBody.append(argData, argLength);
                return true;
            };
        }
    }

    // Applies the bounded waits once to every API client; the prefix is joined in front of each route.
    ApiClient::ApiClient(const std::string& argOrigin, std::string argPrefix, std::chrono::milliseconds argMaxTimeout) :
        memberPrefix(std::move(argPrefix)) {
        if (argOrigin.empty()) {
            return;
        }
        memberClient = std::make_unique<httplib::Client>(argOrigin);
        memberClient->set_connection_timeout(HTTP_CONNECT_TIMEOUT);
        memberClient->set_read_timeout(HTTP_IO_TIMEOUT);
        memberClient->set_write_timeout(HTTP_IO_TIMEOUT);
        memberClient->set_max_timeout(argMaxTimeout);
        memberClient->set_payload_max_length(MAX_RESPONSE_BYTES);
        memberClient->set_keep_alive(false);
        memberClient->set_follow_location(false);
    }

    // Builds an HTTP client for the configured API base with every wait bounded (see json_http.h). The base was
    // validated at startup; anything other than a plain http:// base gets a client that never connects, so the
    // text is never handed to the library and no request can reach another address or drop to plain text.
    ApiClient makeApiClient(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout) {
        const auto url = ServerUrl::parse(argApiBase);
        if (!url || url->scheme() != ServerUrl::Scheme::HTTP) {
            return ApiClient(std::string(), std::string(), argMaxTimeout);
        }
        return ApiClient(url->httpOrigin(), url->path(), argMaxTimeout);
    }

    // This GET checks Content-Length and counts the received bytes itself (plain, chunked or unframed bodies
    // alike). The library limit stays one receive buffer above the route limit, so it never refuses a body first.
    TurnResponse getTurnResource(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout, const std::string& argPath) {
        auto client = makeApiClient(argApiBase, argMaxTimeout);
        client.set_payload_max_length(MAX_TURN_RESPONSE_BYTES + CPPHTTPLIB_RECV_BUFSIZ);
        TurnResponse result;
        int  status = 0;
        bool overflow = false;
        const auto response = client.Get(argPath,
            [&](const httplib::Response& argResponse) {
                status = argResponse.status;
                if (argResponse.has_header("Content-Length") && argResponse.get_header_value_u64("Content-Length") > MAX_TURN_RESPONSE_BYTES) {
                    overflow = true;
                    return false;
                }
                return true;
            },
            boundedBody(result.body, overflow));
        if (overflow && status == 200) {
            // Only a successful status makes the size a definite refusal; any other oversized reply stays a retryable failure.
            result.body.clear();
            result.tooLarge = true;
            return result;
        }
        if (!response) {
            result.body.clear();
            result.error = response.error();
            return result;
        }
        result.status = response->status;
        return result;
    }

    // The library's Post has no response handler, so an aborted body carries no status and any over-limit body
    // is refused. The server's error bodies are a few hundred bytes, so a real 502/503/504 stays retryable.
    TurnResponse postTurnRequest(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout, const std::string& argPath,
        const std::string& argBody) {
        auto client = makeApiClient(argApiBase, argMaxTimeout);
        client.set_payload_max_length(MAX_TURN_RESPONSE_BYTES + CPPHTTPLIB_RECV_BUFSIZ);
        TurnResponse result;
        bool overflow = false;
        const auto response = client.Post(argPath, httplib::Headers(), argBody, "application/json", boundedBody(result.body, overflow));
        if (overflow) {
            result.body.clear();
            result.tooLarge = true;
            return result;
        }
        if (!response) {
            result.body.clear();
            result.error = response.error();
            return result;
        }
        result.status = response->status;
        return result;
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

    // Posts one serialized body until it is acknowledged, refused or out of attempts.
    // Retries only after a transport error or a gateway status, waits RESULT_POST_BACKOFF
    // between attempts and never starts an attempt that cannot finish before argDeadline.
    template <class AckCheck>
    RequestHandler::PostOutcome RequestHandler::postWithRetry(const std::string& argPath, const std::string& argSerialized,
        std::chrono::steady_clock::time_point argDeadline, const std::string& argEvent, const std::string& argSummary, AckCheck argAcknowledges,
        bool argEchoesTurn) {
        // Serialized once by the caller. A retry re-sends these exact bytes and
        // never captures or presents again; the server stores the first and
        // answers an identical repeat as a duplicate.
        for (int attempt = 1;; ++attempt) {
            if (memberStopping || std::chrono::steady_clock::now() >= argDeadline) {
                return { false, 0 };
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(argDeadline - std::chrono::steady_clock::now());
            // A zero max timeout would mean unbounded in cpp-httplib, so at least 1 ms.
            const auto timeout = (std::max)(std::chrono::milliseconds(1), (std::min)(std::chrono::milliseconds(HTTP_MAX_TIMEOUT), left));
            // An acknowledgement that echoes the whole turn is read with the turn limit; every other route keeps the general one.
            TurnResponse response;
            if (argEchoesTurn) {
                response = postTurnRequest(memberApiBase, timeout, argPath, argSerialized);
            } else {
                auto       client = makeApiClient(memberApiBase, timeout);
                const auto result = client.Post(argPath, argSerialized, "application/json");
                if (result) {
                    response.status = result->status;
                    response.body = result->body;
                } else {
                    response.error = result.error();
                }
            }
            const auto attemptField = " attempt=" + std::to_string(attempt);
            bool       retry = false;
            if (response.tooLarge) {
                // A definite refusal: the same bytes would only bring back the same oversized answer.
                memberLog.write(argEvent + "_response_too_large", argSummary + attemptField + " limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES));
                return { false, 0 };
            } else if (response.status == 0) {
                // Includes a lost acknowledgement: the server may already have stored it.
                memberLog.write(argEvent + "_post_failed", argSummary + attemptField + " error=" + httplib::to_string(response.error));
                retry = true;
            } else if (response.status == 200) {
                const bool matched = argAcknowledges(parseBoundedJson(response.body));
                memberLog.write(argEvent + (matched ? "_posted" : "_ack_mismatch"), argSummary + attemptField + " http_status=200");
                return { matched, 200 };
            } else {
                memberLog.write(argEvent + "_refused", argSummary + attemptField + " http_status=" + std::to_string(response.status));
                retry = transientStatus(response.status);
                if (!retry) {
                    return { false, response.status };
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
        const auto response = getTurnResource(memberApiBase, HTTP_MAX_TIMEOUT, "/api/v1/dialogue/turns/" + fences.turnId);
        if (response.status != 200) {
            memberLog.write("turn_fetch_failed", fields + turnFailureField(response));
            return;
        }
        const auto doc = parseBoundedJson(response.body);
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

        if (outcome.errorCode.empty()) {
            const auto ctx = memberContext.snapshot();
            auto plugin = outcome.snapshot.provenance.plugin;
            std::transform(plugin.begin(), plugin.end(), plugin.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const json actors = json::array({{{"rid", formIdHex(outcome.snapshot.rid)}, {"plugin", plugin},
                {"local_form_id", localIdHex(outcome.snapshot.provenance.localFormId)}}});
            const auto approval = ctx.revision == fences.contextRevision ? approveActors(ctx, dumpJson(actors), fences.turnId, localDeadline) : std::nullopt;
            if (!approval || approval->size() != 1) {
                outcome = {};
                outcome.errorCode = "ACTOR_NOT_APPROVED";
                outcome.errorMessage = "activation was refused or could not be confirmed";
            }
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
            body["snapshot"]["crosshair_target"] = nullptr;
            if (s.crosshairTarget) {
                const auto& crosshair = *s.crosshairTarget;
                body["snapshot"]["crosshair_target"] = {
                    { "rid", formIdHex(crosshair.rid) }, { "name", optionalText(crosshair.name) }, { "form_type", crosshair.formType },
                };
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
            [&](const json& argAck) { return acknowledgesSnapshot(argAck, fences, submitted); }, true);
        // Follow from capture as well as notification, so a missed line-ready hint cannot stall playback.
        const auto* mode = stringMember(doc, "speech_mode");
        if (mode && *mode == "segments_v1" && outcome.errorCode.empty()) {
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
        const auto response = getTurnResource(memberApiBase, HTTP_MAX_TIMEOUT, "/api/v1/dialogue/turns/" + fences.turnId);
        if (response.status != 200) {
            memberLog.write("turn_fetch_failed", fields + turnFailureField(response));
            return;
        }
        const auto doc = parseBoundedJson(response.body);
        const auto reject = [&](const std::string& argReason) {
            memberLog.write("turn_reply_rejected", fields + " reason=" + argReason);
        };
        const auto* mode = doc.is_object() ? stringMember(doc, "speech_mode") : nullptr;
        if (mode && *mode == "segments_v1") {
            beginSegments(argItem);
            return;
        }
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
        std::vector<DisplaySegment> displaySegments;
        const auto format = doc.find("presentation_format");
        const auto segments = reply->find("segments");
        const bool voicedNarration = format != doc.end() && format->is_string() && *format == "narration_voice_v1";
        const bool narration = voicedNarration || (format != doc.end() && format->is_string() && *format == "narration_text_v1");
        const auto requestedFormat = doc.find("requested_presentation_format");
        const auto speechMode = doc.find("speech_mode");
        if (voicedNarration && (requestedFormat == doc.end() || !requestedFormat->is_string() || *requestedFormat != "narration_voice_v1"
            || (speechMode != doc.end() && (!speechMode->is_string() || *speechMode != "single")))) {
            reject("invalid_narration_audio");
            return;
        }
        if (format != doc.end() && (!format->is_string() || (*format != "plain" && !narration))) {
            reject("invalid_presentation_format");
            return;
        }
        if (narration != (segments != reply->end())) {
            reject("invalid_narration_display");
            return;
        }
        if (narration) {
            auto checked = readNarrationDisplay(dumpJson(*segments), *text);
            if (!checked) {
                reject("invalid_narration_display");
                return;
            }
            displaySegments = std::move(*checked);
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
        if (voicedNarration && (speechIt == reply->end() || speechIt->is_null())) {
            reject("missing_narration_audio");
            return;
        }
        if (speechIt != reply->end() && !speechIt->is_null()) {
            VoiceJob job;
            if (!readSpeechMeta(*speechIt, job.speech, voicedNarration)) {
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
            // Plain and text-only narration audio is the validated dialogue projection, so unvoiced asides
            // never disqualify it. Voiced narration speaks every ordered role and is eligible only as all dialogue.
            bool spokenAccepted = true;
            if (voicedNarration) {
                std::string spoken;
                for (const auto& segment : displaySegments) {
                    if (!spoken.empty()) { spoken += ' '; }
                    spoken += segment.text;
                }
                const bool allDialogue = std::all_of(displaySegments.begin(), displaySegments.end(),
                    [](const DisplaySegment& argSegment) { return argSegment.kind == "dialogue"; });
                spokenAccepted = job.setSpokenText(std::move(spoken), allDialogue);
            } else {
                spokenAccepted = job.setSpokenText(*text, true);
            }
            if (!spokenAccepted) {
                memberLog.write("turn_voice_text_unbounded", fields + " speech_id=" + job.speech.speechId);
            }
            voice = std::move(job);
        }

        PresentOutcome outcome;
        try {
            const auto wait = (std::min)(std::chrono::milliseconds(CAPTURE_WAIT), remaining);
            if (narration) {
                outcome = memberDialogue.presentNarrationTurn(fences, rid, expected, *speaker, *text, displaySegments, voice.has_value(), localDeadline, wait);
            } else if (voice) {
                outcome = memberDialogue.presentVoicedTurn(fences, rid, expected, *speaker, *text, localDeadline, wait);
            } else {
                outcome = memberDialogue.presentTurn(fences, rid, expected, *speaker, *text, localDeadline, wait);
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
            memberLog.write("turn_presented", fields + " speaker=" + escapeControls(*speaker) + " text=" + escapeControls(*text));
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
            const auto response = postTurnRequest(memberApiBase, HTTP_MAX_TIMEOUT, "/api/v1/dialogue/cancel", dumpJson({
                { "turn_id", turn.item.fences.turnId }, { "client_id", turn.item.clientId },
                { "game_instance_id", turn.item.fences.instanceId }, { "context_revision", turn.item.fences.contextRevision },
                { "load_generation", turn.loadGeneration }
            }));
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
        const auto path = "/api/v1/dialogue/turns/" + fences.turnId;
        // An oversized body is a definite refusal: stop once with the existing failure reason; spoken receipts stay recorded.
        const auto refuseTooLarge = [&](const char* argResource) {
            memberLog.write("segments_response_too_large", fenceFields(fences) + " resource=" + argResource +
                " limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES));
            endSegments(false, "playback_failed");
        };
        const auto response = getTurnResource(memberApiBase, fetchTimeout, path);
        if (response.tooLarge) {
            refuseTooLarge("turn");
            return;
        }
        if (response.status == 0 || transientStatus(response.status)) {
            return;
        }
        auto turn = parseBoundedJson(response.body);
        const auto matches = [&](const json& argTurn) {
            std::uint32_t generation = 0;
            return argTurn.is_object() && argTurn.value("schema", std::string()) == TURN_SCHEMA &&
                argTurn.value("turn_id", std::string()) == fences.turnId &&
                argTurn.value("client_id", std::string()) == item.clientId &&
                argTurn.value("game_instance_id", std::string()) == fences.instanceId &&
                argTurn.value("speech_mode", std::string()) == "segments_v1" &&
                revisionMember(argTurn, "context_revision") == fences.contextRevision &&
                revisionMember(argTurn, "turn_revision") == fences.turnRevision &&
                uint32Member(argTurn, "load_generation", generation) && generation == sequence.loadGeneration && generation == ctx.loadGeneration;
        };
        if (response.status != 200 || !matches(turn)) {
            endSegments(false, "playback_failed");
            return;
        }
        const auto status = turn.value("status", std::string());
        if (status == "queued" || status == "capture_pending") {
            return;
        }
        if (status != "generating" && status != "ready") {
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
        const auto list = parseBoundedJson(listResponse.body);
        if (listResponse.status != 200 || !list.is_object() || !list.contains("turn") || !matches(list["turn"]) ||
            !list.contains("generation_complete") || !list["generation_complete"].is_boolean() ||
            !list.contains("speeches") || !list["speeches"].is_array() || list["speeches"].size() > 8) {
            endSegments(false, "playback_failed");
            return;
        }
        turn = list["turn"];
        // Paired roles retain one immutable reader state and one output owner through the final display observation.
        const auto roleFormat = turn.find("presentation_format");
        const auto capability = turn.find("requested_presentation_format");
        const bool invalidCapability = capability != turn.end() && (!capability->is_string()
            || (*capability != "narration_text_v1" && *capability != "narration_voice_v1") || roleFormat == turn.end());
        const auto& roleLines = list["speeches"];
        const bool tagged = std::any_of(roleLines.begin(), roleLines.end(), [](const json& line) {
            return line.is_object() && (line.contains("segments") || line.contains("display_start")
                || (line.contains("content") && line["content"] == "ordered_segments"));
        });
        std::optional<ProgressiveNarrationView> roleView;
        if (tagged || invalidCapability || (roleFormat != turn.end() && *roleFormat != "plain")) {
            roleView = readProgressiveNarration(listResponse.body, sequence.roles ? &*sequence.roles : nullptr);
            if (!roleView || !isChatTurn(fences.turnId)) {
                endSegments(false, "invalid_audio");
                return;
            }
        }
        const auto effectiveFormat = roleView ? roleView->format : std::string("plain");
        if (!sequence.format.empty() && sequence.format != effectiveFormat) {
            endSegments(false, "invalid_audio");
            return;
        }
        sequence.format = effectiveFormat;
        sequence.roles = roleView;
        const bool complete = list["generation_complete"].get<bool>();
        if (turn.value("status", std::string()) != (complete ? "ready" : "generating")) {
            endSegments(false, "playback_failed");
            return;
        }
        const auto& lines = list["speeches"];
        std::vector<std::string> descriptions;
        std::vector<SpeechMeta> metadata;
        std::vector<std::string> deliveries;
        std::size_t textBytes = 0;
        std::size_t textCharacters = 0;
        for (const auto& line : lines) {
            if (!line.is_object() || !line.contains("text") || !line["text"].is_string() || !line.contains("delivery")) {
                endSegments(false, "invalid_audio");
                return;
            }
            auto audio = line;
            audio["content_type"] = "audio/wav"; // segments_v1 defines PCM WAV; bytes are independently checked before playing
            SpeechMeta meta;
            const auto text = line["text"].get<std::string>();
            textBytes += text.size();
            textCharacters += static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; }));
            if (!readSpeechMeta(audio, meta, roleView.has_value()) || !validChatText(text) || textBytes > 1600 || textCharacters > 400 ||
                std::any_of(metadata.begin(), metadata.end(), [&](const SpeechMeta& argMeta) { return argMeta.speechId == meta.speechId; })) {
                endSegments(false, "invalid_audio");
                return;
            }
            std::string delivery;
            if (!line["delivery"].is_null()) {
                const auto& receipt = line["delivery"];
                if (!receipt.is_object() || receipt.value("speech_id", std::string()) != meta.speechId ||
                    receipt.value("turn_id", std::string()) != fences.turnId) {
                    endSegments(false, "playback_failed");
                    return;
                }
                delivery = receipt.value("status", std::string());
                if (delivery != "spoken" && delivery != "not_spoken") {
                    endSegments(false, "playback_failed");
                    return;
                }
            }
            audio.erase("delivery");
            descriptions.push_back(dumpJson(audio));
            metadata.push_back(std::move(meta));
            deliveries.push_back(std::move(delivery));
        }
        if (descriptions.size() < sequence.lines.size() || !std::equal(sequence.lines.begin(), sequence.lines.end(), descriptions.begin()) ||
            (complete && lines.empty())) {
            endSegments(false, "playback_failed");
            return;
        }
        sequence.lines = std::move(descriptions);
        const auto target = turn.find("target");
        const auto* ridText = stringMember(turn, "target_rid");
        const auto* plugin = target != turn.end() && target->is_object() ? stringMember(*target, "plugin") : nullptr;
        const auto* local = plugin ? stringMember(*target, "local_form_id") : nullptr;
        const auto* speaker = plugin ? stringMember(*target, "name") : nullptr;
        std::uint32_t rid = 0;
        if (!ridText || !parseRid(*ridText, rid) || !plugin || plugin->empty() || !local || local->size() != 6 ||
            !std::all_of(local->begin(), local->end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); }) ||
            !speaker || speaker->empty() || speaker->size() > MAX_NAME_BYTES) {
            endSegments(false, "target_unavailable");
            return;
        }
        const auto identity = dumpJson(json{ { "rid", *ridText }, { "target", *target } });
        if (!sequence.target.empty() && sequence.target != identity) {
            endSegments(false, "target_unavailable");
            return;
        }
        sequence.target = identity;
        // Both incremental and final displays use a full prefix containing dialogue, never an aside-only reply.
        const auto dialogueProjection = [](const std::vector<DisplaySegment>& roles) {
            std::string result;
            for (const auto& role : roles) {
                if (role.kind == "dialogue") {
                    if (!result.empty()) { result += ' '; }
                    result += role.text;
                }
            }
            return result;
        };
        if (sequence.ticket) {
            if (!sequence.ticket->ended()) {
                return;
            }
            if (!sequence.ticket->spoken()) {
                const auto reason = sequence.ticket->reason();
                const auto& job = sequence.ticket->job();
                if (complete && sequence.completed < metadata.size() && job.speech.speechId == metadata[sequence.completed].speechId
                    && job.fences.turnId == fences.turnId && job.fences.instanceId == fences.instanceId
                    && job.fences.contextRevision == fences.contextRevision && job.fences.turnRevision == fences.turnRevision
                    && job.clientId == item.clientId && job.loadGeneration == sequence.loadGeneration
                    && memberContext.voiceCurrent(fences.contextRevision, fences.turnRevision)
                    && std::chrono::steady_clock::now() < sequence.deadline
                    && std::all_of(deliveries.begin(), deliveries.begin() + sequence.completed, [](const auto& value) { return value == "spoken"; })) {
                    if (deliveries[sequence.completed].empty()) {
                        return; // Use the existing receipt/deadline wait; never replay while its POST is still in flight.
                    }
                    const auto* recordedReason = stringMember(lines[sequence.completed]["delivery"], "reason");
                    if (deliveries[sequence.completed] == "not_spoken" && recordedReason && validDeliveryReason(*recordedReason)
                        && *recordedReason == reason) {
                        // Preserve the real failed ending while its exact durable receipt settles the chat result.
                        endSegments(false, reason, false);
                        return;
                    }
                }
                endSegments(false, reason);
                return;
            }
            if (sequence.completed < metadata.size() && sequence.ticket->job().speech.speechId == metadata[sequence.completed].speechId) {
                if (deliveries[sequence.completed].empty()) {
                    return; // the bounded receipt retries may still be running; never replay
                }
                if (deliveries[sequence.completed] != "spoken") {
                    endSegments(false, "playback_failed");
                    return;
                }
                ++sequence.completed;
            }
        }
        for (std::size_t index = 0; index < sequence.completed; ++index) {
            if (deliveries[index] != "spoken") {
                endSegments(false, "playback_failed");
                return;
            }
        }
        if (complete && sequence.completed == lines.size()) {
            if (roleView && roleView->needsPresentation) {
                // Keep the output reservation until the exact final unvoiced display path and its bounded report settle.
                const ReferenceProvenance expected{*plugin, static_cast<std::uint32_t>(std::stoul(*local, nullptr, 16))};
                const auto shown = memberDialogue.presentProgressiveNarration(fences, rid, expected, *speaker,
                    dialogueProjection(roleView->segments), roleView->segments, true, sequence.deadline, CAPTURE_WAIT);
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
                    const auto stored = getTurnResource(memberApiBase, HTTP_MAX_TIMEOUT, path);
                    if (stored.tooLarge) {
                        refuseTooLarge("turn");
                        return;
                    }
                    const auto observed = stored.status == 200 ? parseBoundedJson(stored.body) : json();
                    if (matches(observed) && observed.value("status", std::string()) == "ready") {
                        const auto confirmed = readProgressiveNarration(dumpJson(json{{"turn", observed}, {"generation_complete", true}, {"speeches", lines}}), &*roleView);
                        const auto display = observed.find("presentation");
                        reported = confirmed && display != observed.end() && display->is_object()
                            && display->value("outcome", std::string()) == "presented" && display->contains("reason") && (*display)["reason"].is_null()
                            && display->contains("at") && (*display)["at"].is_string() && !(*display)["at"].get_ref<const std::string&>().empty();
                    }
                }
                if (!reported || !memberContext.voiceCurrent(fences.contextRevision, fences.turnRevision)) {
                    endSegments(false, "playback_failed");
                    return;
                }
            }
            endSegments(true, {});
            return;
        }
        const auto expires = expiryMember(turn);
        if (expires <= 0) {
            endSegments(false, "playback_failed");
            return;
        }
        sequence.deadline = (std::min)(sequence.deadline, fetchStart + std::chrono::milliseconds(expires));
        if (sequence.completed == lines.size()) {
            return; // more model/TTS work is still pending
        }
        // A receipt without our own playback record is uncertain, not permission to skip/replay.
        for (std::size_t index = 0; index < deliveries.size(); ++index) {
            if ((index < sequence.completed && deliveries[index] != "spoken") ||
                (index >= sequence.completed && !deliveries[index].empty())) {
                endSegments(false, "playback_failed");
                return;
            }
        }
        VoiceJob job;
        job.fences = fences;
        job.clientId = item.clientId;
        job.loadGeneration = ctx.loadGeneration;
        job.rid = rid;
        job.provenance = { *plugin, static_cast<std::uint32_t>(std::stoul(*local, nullptr, 16)) };
        job.speech = metadata[sequence.completed];
        job.deadline = sequence.deadline;
        job.progressive = true;
        if (memberVoice->seen(job.speech.speechId)) {
            endSegments(false, "playback_failed");
            return;
        }
        const auto text = lines[sequence.completed]["text"].get<std::string>();
        // The unit's validated text is what was synthesized: dialogue only for text-only narration, every
        // ordered role for voiced narration, which stays eligible only when all of this unit's roles are dialogue.
        bool unitAllDialogue = true;
        if (roleView && roleView->format == "narration_voice_v1") {
            const auto& unit = lines[sequence.completed];
            const auto start = unit["display_start"].get<std::size_t>();
            const auto stop = start + unit["segments"].size();
            unitAllDialogue = stop <= roleView->segments.size()
                && std::all_of(roleView->segments.begin() + start, roleView->segments.begin() + stop,
                    [](const DisplaySegment& argSegment) { return argSegment.kind == "dialogue"; });
        }
        if (!job.setSpokenText(text, unitAllDialogue)) {
            memberLog.write("segments_voice_text_unbounded", fenceFields(fences) + " speech_id=" + job.speech.speechId);
        }
        sequence.lastJob = std::make_shared<VoiceJob>(job);
        PresentOutcome outcome;
        if (roleView) {
            const auto& line = lines[sequence.completed];
            const auto end = line["display_start"].get<std::size_t>() + line["segments"].size();
            const std::vector<DisplaySegment> prefix(roleView->segments.begin(), roleView->segments.begin() + end);
            outcome = memberDialogue.presentProgressiveNarration(fences, rid, job.provenance, *speaker,
                dialogueProjection(prefix), prefix, sequence.presented, sequence.deadline, CAPTURE_WAIT);
            if (outcome.unknown) {
                // This real audio unit was never dispatched; earlier spoken observations remain untouched.
                memberVoice->refuse(job, "playback_failed");
                finishReply(fences, Presentation::UNKNOWN, {});
                endSegments(false, "playback_failed");
                return;
            }
        } else if (sequence.presented) {
            outcome = memberDialogue.presentSegment(fences, rid, job.provenance, *speaker, text, sequence.deadline, CAPTURE_WAIT);
        } else {
            outcome = memberDialogue.presentVoicedTurn(fences, rid, job.provenance, *speaker, text, sequence.deadline, CAPTURE_WAIT);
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
        return postWithRetry("/api/v1/game/dialogue/turns/" + argFences.turnId + "/presentation", serialized,
            std::chrono::steady_clock::now() + PRESENTATION_REPORT_BUDGET, "turn_presentation", summary,
            [&](const json& argAck) { return acknowledgesPresentation(argAck, argFences, submitted); }, true).acknowledged;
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
        const auto result = postWithRetry("/api/v1/game/characters/activation", dumpJson(request), argDeadline, "actor_activation",
            "request_id=" + argRequestId, [&](const json& ack) {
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
