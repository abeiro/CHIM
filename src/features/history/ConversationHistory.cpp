// Builds the Conversation History request, checks the server's page, writes the page's
// view and runs the single fetch worker (see ConversationHistory.h).

#include "features/history/ConversationHistory.h"

#include "json_http.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <exception>
#include <initializer_list>

namespace chim {
    namespace {
        using json = nlohmann::json;

        constexpr std::size_t MAX_PLUGIN_BYTES = 256;

        // Upper-case hex of argValue with exactly argDigits digits.
        std::string upperHex(std::uint32_t argValue, int argDigits) {
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "%0*X", argDigits, argValue);
            return buffer;
        }

        // 32 lower-case hex characters, as game_instance_id and client_id.
        bool isHexId(const std::string& argText) {
            return argText.size() == 32 && std::all_of(argText.begin(), argText.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        }

        // 1-256 printable ASCII characters ending in .esm, .esp or .esl (any case).
        bool isPluginName(const std::string& argName) {
            if (argName.empty() || argName.size() > MAX_PLUGIN_BYTES) {
                return false;
            }
            std::string lower;
            for (const char c : argName) {
                if (c < 0x20 || c > 0x7E) {
                    return false;
                }
                lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            }
            const auto suffix = lower.size() > 4 ? lower.substr(lower.size() - 4) : std::string();
            return suffix == ".esm" || suffix == ".esp" || suffix == ".esl";
        }

        // A JSON integer in [argMin, argMax].
        bool readCount(const json& argValue, std::uint64_t argMin, std::uint64_t argMax, std::uint64_t& argOut) {
            if (argValue.is_number_unsigned()) {
                argOut = argValue.get<std::uint64_t>();
            } else if (argValue.is_number_integer() && argValue.get<std::int64_t>() >= 0) {
                argOut = static_cast<std::uint64_t>(argValue.get<std::int64_t>());
            } else {
                return false;
            }
            return argOut >= argMin && argOut <= argMax;
        }

        // True when argObject is an object with exactly the members in argKeys. Extra
        // members are refused, so a server that starts returning anything the contract
        // excludes (IDs, rids, timestamps) is noticed rather than silently accepted.
        bool hasExactKeys(const json& argObject, std::initializer_list<const char*> argKeys) {
            if (!argObject.is_object() || argObject.size() != argKeys.size()) {
                return false;
            }
            return std::all_of(argKeys.begin(), argKeys.end(), [&argObject](const char* key) { return argObject.contains(key); });
        }

        // A string member of 1..argMaxCodePoints Unicode code points with no C0 control
        // character and no DEL, exactly the server's stored-text rule; C1 (U+0080-U+009F) is
        // allowed there, so it is allowed here and cannot make a valid page fail. The parser
        // has already rejected invalid UTF-8, so the code point is decoded from the lead byte.
        bool readDisplayText(const json& argObject, const char* argKey, std::size_t argMaxCodePoints, std::string& argOut) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end() || !it->is_string()) {
                return false;
            }
            const auto& text = it->get_ref<const std::string&>();
            if (text.empty() || text.size() > argMaxCodePoints * 4) {
                return false;
            }
            std::size_t codePoints = 0;
            for (std::size_t i = 0; i < text.size();) {
                const auto    lead = static_cast<unsigned char>(text[i]);
                std::size_t   length = lead < 0x80 ? 1 : (lead < 0xE0 ? 2 : (lead < 0xF0 ? 3 : 4));
                std::uint32_t cp = length == 1 ? lead : (lead & (0x7F >> length));
                if (i + length > text.size()) {
                    return false;
                }
                for (std::size_t k = 1; k < length; ++k) {
                    cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
                }
                if (cp < 0x20 || cp == 0x7F) {
                    return false;
                }
                ++codePoints;
                i += length;
            }
            if (codePoints > argMaxCodePoints) {
                return false;
            }
            argOut = text;
            return true;
        }

        // Builds a result with no page.
        HistoryResult failure(const HistoryRequest& argRequest, NpcDetailsState argState, const char* argReason) {
            HistoryResult result;
            result.requestGeneration = argRequest.requestGeneration;
            result.state = argState;
            result.reason = argReason;
            return result;
        }

        // Maps a non-200 answer by its status and error code. A 404 or 405 means the server
        // predates this route; a refused cursor is reported apart from other bad requests.
        HistoryResult errorResult(const HistoryRequest& argRequest, int argStatus, const std::string& argBody) {
            std::string code;
            if (argBody.size() <= HistoryMessages::MAX_RESPONSE_BYTES) {
                const auto doc = parseBoundedJson(argBody);
                const auto it = doc.is_object() ? doc.find("error") : doc.end();
                if (doc.is_object() && it != doc.end() && it->is_string() && it->get_ref<const std::string&>().size() <= 64) {
                    code = it->get<std::string>();
                }
            }
            if (argStatus == 404 || argStatus == 405) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "route_missing");
            }
            if (argStatus == 409 && (code == "stale_context" || code == "no_context" || code == "context_not_ready")) {
                return failure(argRequest, NpcDetailsState::STALE, code == "stale_context" ? "stale_context" : (code == "no_context" ? "no_context" : "context_not_ready"));
            }
            if (argStatus == 403) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "refused");
            }
            if (argStatus == 400) {
                const char* reason = code == "identity_rejected" ? "identity_rejected" : (code == "invalid_cursor" ? "invalid_cursor" : "bad_request");
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, reason);
            }
            if (argStatus == 503) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "server_unavailable");
            }
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "http_error");
        }

        // Reads the turns array into argOut: at most PAGE_SIZE exchanges, strictly
        // ascending and below the request's cursor, each with exactly its documented members.
        bool readTurns(const json& argTurns, const std::optional<std::uint64_t>& argBefore, std::vector<HistoryTurn>& argOut) {
            if (!argTurns.is_array() || argTurns.size() > HistoryMessages::PAGE_SIZE) {
                return false;
            }
            for (const auto& item : argTurns) {
                HistoryTurn turn;
                if (!hasExactKeys(item, { "turn_revision", "player", "npc" }) ||
                    !readCount(item["turn_revision"], 1, HistoryMessages::MAX_REVISION, turn.turnRevision)) {
                    return false;
                }
                if ((argBefore && turn.turnRevision >= *argBefore) || (!argOut.empty() && turn.turnRevision <= argOut.back().turnRevision)) {
                    return false;
                }
                const auto& player = item["player"];
                const auto& npc = item["npc"];
                std::string playerLabel;
                std::string delivery;
                if (!hasExactKeys(player, { "label", "text" }) || !readDisplayText(player, "label", 3, playerLabel) || playerLabel != "You" ||
                    !readDisplayText(player, "text", HistoryMessages::MAX_PLAYER_CODE_POINTS, turn.playerText)) {
                    return false;
                }
                if ((!hasExactKeys(npc, { "label", "text", "delivery" }) && !hasExactKeys(npc, { "label", "text", "delivery", "segments" })) || !readDisplayText(npc, "label", HistoryMessages::MAX_LABEL_CODE_POINTS, turn.npcLabel) ||
                    !readDisplayText(npc, "text", HistoryMessages::MAX_NPC_CODE_POINTS, turn.npcText) || !readDisplayText(npc, "delivery", 16, delivery) ||
                    (delivery != "spoken" && delivery != "presented")) {
                    return false;
                }
                if (npc.contains("segments")) {
                    auto checked = readNarrationDisplay(dumpJson(npc["segments"]), turn.npcText);
                    if (!checked) {
                        return false;
                    }
                    turn.segments = std::move(*checked);
                }
                turn.spoken = delivery == "spoken";
                argOut.push_back(std::move(turn));
            }
            return true;
        }

        // Reads the page object against the request's cursor and the turns already read.
        // An older cursor must exist exactly when has_more is true, be no newer than the
        // oldest turn shown and lie strictly below the request's cursor, so paging always
        // moves backwards and ends. The server's cursor is the oldest row it scanned, so it
        // may be older than every turn shown, and a page may hold no turns at all.
        bool readPaging(const json& argPage, const std::optional<std::uint64_t>& argBefore, HistoryPage& argOut) {
            std::uint64_t size = 0;
            if (!hasExactKeys(argPage, { "size", "before_turn_revision", "has_more", "next_before_turn_revision" }) ||
                !readCount(argPage["size"], HistoryMessages::PAGE_SIZE, HistoryMessages::PAGE_SIZE, size) || !argPage["has_more"].is_boolean()) {
                return false;
            }
            const auto& echo = argPage["before_turn_revision"];
            std::uint64_t echoed = 0;
            if (argBefore ? !(readCount(echo, 1, HistoryMessages::MAX_REVISION, echoed) && echoed == *argBefore) : !echo.is_null()) {
                return false;
            }
            argOut.hasMore = argPage["has_more"].get<bool>();
            const auto& next = argPage["next_before_turn_revision"];
            if (!argOut.hasMore) {
                return next.is_null();
            }
            std::uint64_t cursor = 0;
            if (!readCount(next, 1, HistoryMessages::MAX_REVISION, cursor) || (argBefore && cursor >= *argBefore) ||
                (!argOut.turns.empty() && cursor > argOut.turns.front().turnRevision)) {
                return false;
            }
            argOut.nextBefore = cursor;
            return true;
        }
    }

    // Checks every field against the server's documented formats before writing the body.
    std::string HistoryMessages::requestBody(const HistoryRequest& argRequest) {
        const auto& plugin = argRequest.provenance.plugin;
        if (!isHexId(argRequest.instanceId) || !isHexId(argRequest.clientId) || argRequest.contextRevision == 0 || argRequest.contextRevision > MAX_REVISION ||
            (argRequest.rid >> 24) == 0xFF || argRequest.provenance.localFormId > 0xFFFFFF || !isPluginName(plugin) ||
            (argRequest.before && (*argRequest.before == 0 || *argRequest.before > MAX_REVISION))) {
            return {};
        }
        return dumpJson({
            { "game_instance_id", argRequest.instanceId },
            { "client_id", argRequest.clientId },
            { "context_revision", argRequest.contextRevision },
            { "load_generation", argRequest.loadGeneration },
            { "target",
              {
                  { "rid", upperHex(argRequest.rid, 8) },
                  { "plugin", plugin },
                  { "local_form_id", upperHex(argRequest.provenance.localFormId, 6) },
              } },
            { "presentation_format", "narration_text_v1" },
            { "before_turn_revision", argRequest.before ? json(*argRequest.before) : json(nullptr) },
        });
    }

    // Unreachable server: OFFLINE. Non-200: by status and code. 200: exact members,
    // schema, echoed context (else STALE), scope, consistent target and history status,
    // checked turns and paging, or UNAVAILABLE invalid_response.
    HistoryResult HistoryMessages::readResponse(const HistoryRequest& argRequest, const NpcHttpResponse& argResponse) {
        if (!argResponse.reached) {
            return failure(argRequest, NpcDetailsState::OFFLINE, "unreachable");
        }
        if (argResponse.status != 200) {
            return errorResult(argRequest, argResponse.status, argResponse.body);
        }
        if (argResponse.body.size() > MAX_RESPONSE_BYTES) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        const auto doc = parseBoundedJson(argResponse.body);
        if (!hasExactKeys(doc, { "schema", "context", "scope", "target", "history", "turns", "page" }) || !doc["schema"].is_string() ||
            doc["schema"].get_ref<const std::string&>() != SCHEMA) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }

        const auto&   context = doc["context"];
        std::uint64_t contextRevision = 0;
        std::uint64_t loadGeneration = 0;
        if (!hasExactKeys(context, { "game_instance_id", "client_id", "context_revision", "load_generation" }) || !context["game_instance_id"].is_string() ||
            !context["client_id"].is_string() || !readCount(context["context_revision"], 1, MAX_REVISION, contextRevision) ||
            !readCount(context["load_generation"], 0, 0xFFFFFFFFULL, loadGeneration)) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        if (context["game_instance_id"].get_ref<const std::string&>() != argRequest.instanceId || context["client_id"].get_ref<const std::string&>() != argRequest.clientId ||
            contextRevision != argRequest.contextRevision || loadGeneration != argRequest.loadGeneration) {
            return failure(argRequest, NpcDetailsState::STALE, "context_mismatch");
        }

        // The target and history status must agree: an unknown target has no history, and a
        // known one has a positive character ID (kept only for this check).
        HistoryPage   page;
        const auto&   target = doc["target"];
        const auto&   history = doc["history"];
        std::uint64_t characterId = 0;
        if (!doc["scope"].is_string() || doc["scope"].get_ref<const std::string&>() != "current_load" || !hasExactKeys(target, { "status", "character_id" }) ||
            !target["status"].is_string() || !hasExactKeys(history, { "status" }) || !history["status"].is_string()) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        const auto& targetStatus = target["status"].get_ref<const std::string&>();
        page.status = history["status"].get<std::string>();
        page.known = targetStatus == "known";
        const bool knownOk = page.known && readCount(target["character_id"], 1, MAX_REVISION, characterId) && (page.status == "has_turns" || page.status == "empty");
        const bool unknownOk = targetStatus == "unknown" && target["character_id"].is_null() && page.status == "unknown_character";
        if (!knownOk && !unknownOk) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        if (!readTurns(doc["turns"], argRequest.before, page.turns) || !readPaging(doc["page"], argRequest.before, page)) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        // has_turns always lists turns and empty never does. An empty page may still have an
        // older page (every scanned row was skipped or withheld); unknown_character has none.
        if ((page.status == "has_turns") == page.turns.empty() || (page.status == "unknown_character" && page.hasMore)) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }

        HistoryResult result;
        result.requestGeneration = argRequest.requestGeneration;
        result.state = NpcDetailsState::READY;
        result.page = std::move(page);
        return result;
    }

    // The History part of a menu snapshot. The answer is present only when ready; turn
    // revisions and cursors stay native, so the page can only ask for older or newest.
    json historyPageJson(const HistoryPageView& argView) {
        json view = {
            { "state", NpcDetailsMessages::stateName(argView.state) },
            { "reason", argView.reason },
            { "request", argView.request },
            { "page", argView.pageIndex },
            { "answer", nullptr },
        };
        if (argView.state != NpcDetailsState::READY || !argView.page) {
            return view;
        }
        const auto& page = *argView.page;
        json        turns = json::array();
        for (const auto& turn : page.turns) {
            turns.push_back({
                { "player", turn.playerText },
                { "npcLabel", turn.npcLabel },
                { "npcText", turn.npcText },
                { "delivery", turn.spoken ? "spoken" : "presented" },
            });
            if (!turn.segments.empty()) {
                turns.back()["segments"] = json::parse(narrationDisplayJson(turn.segments));
            }
        }
        view["answer"] = {
            { "target", page.known ? "known" : "unknown" },
            { "status", page.status },
            { "turns", turns },
            { "hasMore", page.hasMore },
        };
        return view;
    }

    // Keeps the API base; start() launches the thread.
    HistoryWorker::HistoryWorker(std::string argApiBase, Log& argLog, std::function<void()> argNotify) :
        memberApiBase(std::move(argApiBase)), memberLog(argLog), memberNotify(std::move(argNotify)) {
        memberFetch = [this](const std::string& argBody) { return httpFetch(argBody); };
    }

    // Keeps the replacement exchange; start() launches the thread.
    HistoryWorker::HistoryWorker(Fetch argFetch, Log& argLog, std::function<void()> argNotify) :
        memberFetch(std::move(argFetch)), memberLog(argLog), memberNotify(std::move(argNotify)) {}

    // The thread uses this object, so it is joined first.
    HistoryWorker::~HistoryWorker() {
        stop();
    }

    // A thread that cannot be created leaves the worker off; submit() then refuses.
    bool HistoryWorker::start() {
        std::lock_guard lock(memberMutex);
        if (memberRunning || memberStopping) {
            return memberRunning;
        }
        try {
            // The thread entry catches any exception escaping run(), so it never ends the
            // game process; the aborted worker closes submit() and settles its newest request.
            memberThread = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    memberLog.writeFailure("history_worker_aborted", {}, {}, std::current_exception());
                    abandonAfterAbort();
                }
            });
        } catch (...) {
            memberLog.write("history_disabled", "reason=worker_start_failed");
            return false;
        }
        memberRunning = true;
        return true;
    }

    // Wakes the thread and joins it; the exchange in flight is bounded by REQUEST_TIMEOUT.
    void HistoryWorker::stop() {
        {
            std::lock_guard lock(memberMutex);
            memberStopping = true;
            memberRunning = false;
            memberWaiting.reset();
        }
        memberCv.notify_all();
        if (memberThread.joinable() && memberThread.get_id() != std::this_thread::get_id()) {
            memberThread.join();
        }
    }

    // A malformed request is refused here, so the page never waits for a result that cannot come.
    bool HistoryWorker::submit(const HistoryRequest& argRequest) {
        if (HistoryMessages::requestBody(argRequest).empty()) {
            return false;
        }
        {
            std::lock_guard lock(memberMutex);
            if (!memberRunning || memberStopping) {
                return false;
            }
            memberWaiting = argRequest;
            if (memberResult && memberResult->requestGeneration < argRequest.requestGeneration) {
                memberResult.reset();
            }
        }
        memberCv.notify_one();
        return true;
    }

    // Raises the cut-off; the worker checks it again before keeping a result.
    void HistoryWorker::cancel(std::uint64_t argGeneration) {
        std::lock_guard lock(memberMutex);
        memberCancelledUpTo = (std::max)(memberCancelledUpTo, argGeneration);
        if (memberWaiting && memberWaiting->requestGeneration <= memberCancelledUpTo) {
            memberWaiting.reset();
        }
        if (memberResult && memberResult->requestGeneration <= memberCancelledUpTo) {
            memberResult.reset();
        }
    }

    // The slot holds at most one result.
    std::optional<HistoryResult> HistoryWorker::takeResult() {
        std::lock_guard lock(memberMutex);
        auto            result = std::move(memberResult);
        memberResult.reset();
        return result;
    }

    // One request at a time, as NpcDetailsWorker::run(): a result is kept only when its
    // request was not cancelled or replaced meanwhile, and the owner is notified outside
    // the lock. Building the body, the exchange and reading the answer end as client_error
    // on any exception; what can still escape (a mutex failure) reaches the thread entry,
    // which calls abandonAfterAbort with the generation in flight recorded.
    void HistoryWorker::run() {
        for (;;) {
            std::optional<HistoryRequest> request;
            {
                std::unique_lock lock(memberMutex);
                memberCv.wait(lock, [this]() { return memberStopping || memberWaiting.has_value(); });
                if (memberStopping) {
                    return;
                }
                request = std::move(memberWaiting);
                memberWaiting.reset();
                memberActiveGeneration = request->requestGeneration;
            }
            const std::uint64_t generation = request->requestGeneration;
            char                generationText[24];
            std::snprintf(generationText, sizeof(generationText), "%llu", static_cast<unsigned long long>(generation));

            HistoryResult result;
            try {
                result = HistoryMessages::readResponse(*request, memberFetch(HistoryMessages::requestBody(*request)));
            } catch (...) {
                memberLog.writeFailure("history_failed", "request_generation=", generationText, std::current_exception());
                result = failure(*request, NpcDetailsState::UNAVAILABLE, "client_error");
            }
            try {
                const auto turns = result.page ? result.page->turns.size() : 0;
                memberLog.write("history_result", std::string("request_generation=") + generationText + " state=" + NpcDetailsMessages::stateName(result.state) +
                                                      " reason=" + result.reason + " turns=" + std::to_string(turns));
            } catch (...) {
                // The line could not be built; the result below is still kept.
            }
            bool keep = false;
            {
                std::lock_guard lock(memberMutex);
                memberActiveGeneration.reset();
                const bool newerWaiting = memberWaiting && memberWaiting->requestGeneration > generation;
                keep = !memberStopping && !newerWaiting && generation > memberCancelledUpTo;
                if (keep) {
                    memberResult = std::move(result);
                }
            }
            if (keep) {
                notifyOwner(generationText);
            }
        }
    }

    // Recovery after the worker loop ended with an exception, exactly as
    // NpcDetailsWorker::abandonAfterAbort(): the worker is marked stopped, the waiting and
    // in-flight records are dropped and the newest uncancelled one settles as UNAVAILABLE
    // client_error, so the page is not left loading. Nothing is kept after stop().
    void HistoryWorker::abandonAfterAbort() noexcept {
        const char* stage = "take";
        try {
            bool          deliver = false;
            std::uint64_t newest = 0;
            {
                std::lock_guard lock(memberMutex);
                const bool stopped = memberStopping;
                memberStopping = true;
                memberRunning = false;
                bool pending = false;
                if (memberActiveGeneration) {
                    newest = *memberActiveGeneration;
                    pending = true;
                }
                if (memberWaiting && (!pending || memberWaiting->requestGeneration > newest)) {
                    newest = memberWaiting->requestGeneration;
                    pending = true;
                }
                memberWaiting.reset();
                memberActiveGeneration.reset();
                stage = "settle";
                if (pending && !stopped && newest > memberCancelledUpTo) {
                    HistoryResult result;
                    result.requestGeneration = newest;
                    result.state = NpcDetailsState::UNAVAILABLE;
                    result.reason = "client_error";
                    memberResult = std::move(result);
                    deliver = true;
                }
            }
            char generationText[24];
            std::snprintf(generationText, sizeof(generationText), "%llu", static_cast<unsigned long long>(newest));
            try {
                memberLog.write("history_recovered", std::string("request_generation=") + generationText + (deliver ? " outcome=client_error" : " outcome=none"));
            } catch (...) {
                // The line could not be built; the result is still delivered.
            }
            if (deliver) {
                notifyOwner(generationText);
            }
        } catch (...) {
            memberLog.writeFailure("history_recovery_error", "stage=", stage, std::current_exception());
        }
    }

    // A throwing notifier is logged; the result stays in the slot until the next takeResult().
    void HistoryWorker::notifyOwner(const char* argGeneration) noexcept {
        if (!memberNotify) {
            return;
        }
        try {
            memberNotify();
        } catch (...) {
            memberLog.writeFailure("history_notify_failed", "request_generation=", argGeneration, std::current_exception());
        }
    }

    // POST through the shared bounded client with the response cap raised to the
    // route's 64 KiB; no Origin header is sent and no proxy is configured.
    NpcHttpResponse HistoryWorker::httpFetch(const std::string& argBody) const {
        NpcHttpResponse out;
        auto            client = makeApiClient(memberApiBase, REQUEST_TIMEOUT);
        client.set_payload_max_length(HistoryMessages::MAX_RESPONSE_BYTES);
        const auto response = client.Post(HistoryMessages::ROUTE, argBody, "application/json");
        if (!response) {
            out.error = httplib::to_string(response.error());
            return out;
        }
        out.reached = true;
        out.status = response->status;
        out.body = response->body;
        return out;
    }
}
