// Strict learned wire handling and fixed-route worker. No game, model or mutation dependency.
#include "features/learned/Learned.h"
#include "json_http.h"
#include <algorithm>
#include <cstdio>
#include <initializer_list>
namespace chim {
    namespace {
        using json = nlohmann::json;
        constexpr std::uint64_t MAX_REVISION = 9007199254740991ULL;
        // Exact member names keep raw job/settings/editor data out of this native display.
        bool keys(const json& value, std::initializer_list<const char*> names) {
            if (!value.is_object() || value.size() != names.size()) {
                return false;
            }
            for (const auto name : names) {
                if (!value.contains(name)) {
                    return false;
                }
            }
            return true;
        }
        // Safe integer fields share the menu's JavaScript-compatible bound.
        bool count(const json& value) {
            return (value.is_number_unsigned() && value.get<std::uint64_t>() <= MAX_REVISION) ||
                   (value.is_number_integer() && value.get<std::int64_t>() >= 0 &&
                    value.get<std::int64_t>() <= static_cast<std::int64_t>(MAX_REVISION));
        }
        // Stored learned IDs are opaque, scoped cursors, never mutation authority.
        bool entryId(const std::string& value) {
            return value.size() == 35 && value.compare(0, 3, "ne_") == 0 &&
                   std::all_of(value.begin() + 3, value.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        }
        // A bounded original quote retains its literal UTF-8 bytes; it is never reconstructed or trimmed.
        bool quoteText(const std::string& text) {
            if (text.empty() || !NpcDetailsMessages::validCustomText(text)) {
                return false;
            }
            std::size_t points = 0;
            for (const unsigned char byte : text) {
                if ((byte & 0xC0) != 0x80) {
                    ++points;
                }
            }
            return points <= 500;
        }

        // Match saved learned control rules while preserving every byte of valid UTF-8 prose.
        bool learnedText(const std::string& text) {
            if (text.empty() || !quoteText(text) || text.find("\xE2\x80\xA8") != std::string::npos ||
                text.find("\xE2\x80\xA9") != std::string::npos || text.find("\xEF\xBB\xBF") != std::string::npos) {
                return false;
            }
            bool visible = false;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const auto byte = static_cast<unsigned char>(text[i]);
                if ((byte < 0x20 && byte != 0x0A) || byte == 0x7F ||
                    (byte == 0xC2 && i + 1 < text.size() && static_cast<unsigned char>(text[i + 1]) >= 0x80 &&
                     static_cast<unsigned char>(text[i + 1]) <= 0x9F)) {
                    return false;
                }
                visible = visible || (byte != 0x20 && byte != 0x0A);
            }
            return visible;
        }

        // Safe state/reason only; the worker log never contains entry prose.
        LearnedResult failure(const LearnedRequest& request, NpcDetailsState state, const char* reason) {
            LearnedResult result;
            result.requestGeneration = request.requestGeneration;
            result.state = state;
            result.reason = reason;
            return result;
        }
    }
    // Reuse the established details fence validation, then add learned-specific cursor and placed-reference checks.
    std::string LearnedMessages::requestBody(const LearnedRequest& request) {
        if (request.rid == 0 || request.rid == 0x14 || (request.rid >> 24) == 0xFF ||
            request.provenance.localFormId != (request.rid & ((request.rid >> 24) == 0xFE ? 0xFFF : 0xFFFFFF)) ||
            request.before.has_value() != request.expectedRevision.has_value() ||
            request.before.has_value() != request.expectedEpoch.has_value() || request.characterId == 0 ||
            request.characterId > MAX_REVISION ||
            (request.before &&
             (!entryId(*request.before) || (*request.expectedRevision > MAX_REVISION || *request.expectedEpoch > MAX_REVISION)))) {
            return {};
        }

        NpcDetailsRequest base;
        base.instanceId = request.instanceId;
        base.clientId = request.clientId;
        base.contextRevision = request.contextRevision;
        base.loadGeneration = request.loadGeneration;
        base.rid = request.rid;
        base.provenance = request.provenance;
        const auto raw = NpcDetailsMessages::requestBody(base);
        if (raw.empty()) {
            return {};
        }
        auto doc = parseBoundedJson(raw);
        if (!doc.is_object()) {
            return {};
        }
        if (request.before) {
            doc["before_entry_id"] = *request.before;
            doc["expected_learned_revision"] = *request.expectedRevision;
            doc["expected_learning_epoch"] = *request.expectedEpoch;
        }
        return dumpJson(doc);
    }
    // Only the exact echoed request and bounded personal prose may reach the page.
    LearnedResult LearnedMessages::readResponse(const LearnedRequest& request, const NpcHttpResponse& response) {
        if (!response.reached) {
            return failure(request, NpcDetailsState::OFFLINE, "unreachable");
        }
        if (response.body.size() > MAX_RESPONSE_BYTES) {
            return failure(request, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        if (response.status != 200) {
            const auto error = parseBoundedJson(response.body);
            if (response.status == 404 && error.is_object() && error.contains("error") && error["error"] == "character_not_found") {
                return failure(request, NpcDetailsState::UNKNOWN, "character_not_found");
            }
            if (response.status == 404 || response.status == 405) {
                return failure(request, NpcDetailsState::UNAVAILABLE, "unsupported");
            }
            if (response.status == 409) {
                return failure(request, NpcDetailsState::STALE, "refresh_required");
            }
            return failure(request, NpcDetailsState::UNAVAILABLE, "unavailable");
        }
        const auto doc = parseBoundedJson(response.body);
        const auto sent = parseBoundedJson(requestBody(request));
        if (!keys(doc, {"schema", "context", "target", "character_id", "state", "enabled", "learned_revision", "learning_epoch",
                        "before_entry_id", "entry", "has_more", "older_entry_id"}) ||
            !sent.is_object() || doc["schema"] != SCHEMA || doc["target"] != sent["target"] || !count(doc["character_id"]) ||
            doc["character_id"] != request.characterId ||
            !keys(doc["context"], {"game_instance_id", "client_id", "context_revision", "load_generation"}) ||
            doc["context"] != json({{"game_instance_id", request.instanceId},
                                    {"client_id", request.clientId},
                                    {"context_revision", request.contextRevision},
                                    {"load_generation", request.loadGeneration}}) ||
            doc["before_entry_id"] != (request.before ? json(*request.before) : json(nullptr)) || !doc["has_more"].is_boolean()) {
            return failure(request, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        LearnedPage page;
        page.hasMore = doc["has_more"].get<bool>();
        if (doc["state"] == "no_scope") {
            if (!doc["enabled"].is_null() || !doc["learned_revision"].is_null() || !doc["learning_epoch"].is_null() ||
                !doc["entry"].is_null() || page.hasMore || !doc["older_entry_id"].is_null() || request.before) {
                return failure(request, NpcDetailsState::UNAVAILABLE, "invalid_response");
            }
            page.status = "no_scope";
        } else {
            if (!doc["enabled"].is_boolean() || !count(doc["learned_revision"]) || !count(doc["learning_epoch"]) ||
                (request.expectedRevision &&
                 (doc["learned_revision"] != *request.expectedRevision || doc["learning_epoch"] != *request.expectedEpoch))) {
                return failure(request, NpcDetailsState::UNAVAILABLE, "invalid_response");
            }
            page.enabled = doc["enabled"].get<bool>();
            page.revision = doc["learned_revision"].get<std::uint64_t>();
            page.epoch = doc["learning_epoch"].get<std::uint64_t>();
            if (doc["state"] == "empty") {
                if (!doc["entry"].is_null() || page.hasMore || !doc["older_entry_id"].is_null()) {
                    return failure(request, NpcDetailsState::UNAVAILABLE, "invalid_response");
                }
                page.status = "empty";
            } else if (doc["state"] == "ready") {
                const auto& entry = doc["entry"];
                if (!keys(entry, {"entry_id", "text", "edited", "source"}) || !entry["entry_id"].is_string() ||
                    !entryId(entry["entry_id"].get<std::string>()) || !entry["text"].is_string() ||
                    entry["text"].get_ref<const std::string&>().empty() || !learnedText(entry["text"].get_ref<const std::string&>()) ||
                    !entry["edited"].is_boolean() || (request.before && entry["entry_id"] == *request.before) ||
                    doc["older_entry_id"] != (page.hasMore ? entry["entry_id"] : json(nullptr))) {
                    return failure(request, NpcDetailsState::UNAVAILABLE, "invalid_response");
                }
                const auto& source = entry["source"];
                if (!keys(source, {"role", "quote"}) || (source["role"] != "player" && source["role"] != "npc") ||
                    (!source["quote"].is_null() &&
                     (!source["quote"].is_string() || !quoteText(source["quote"].get_ref<const std::string&>())))) {
                    return failure(request, NpcDetailsState::UNAVAILABLE, "invalid_response");
                }
                page.sourceRole = source["role"];
                if (!source["quote"].is_null()) {
                    page.sourceQuote = source["quote"].get<std::string>();
                }
                page.status = "ready";
                page.entryId = entry["entry_id"];
                page.text = entry["text"];
                page.edited = entry["edited"];
                if (page.hasMore) {
                    page.older = page.entryId;
                }
            } else {
                return failure(request, NpcDetailsState::UNAVAILABLE, "invalid_response");
            }
        }
        LearnedResult result;
        result.requestGeneration = request.requestGeneration;
        result.state = NpcDetailsState::READY;
        result.page = std::move(page);
        return result;
    }
    // The page gets display values only; it cannot choose a scope, entry ID, revision or cursor.
    json learnedPageJson(const LearnedPageView& view) {
        json out = {{"state", NpcDetailsMessages::stateName(view.state)},
                    {"reason", view.reason},
                    {"request", view.request},
                    {"page", view.pageIndex},
                    {"answer", nullptr}};
        if (view.state == NpcDetailsState::READY && view.page) {
            const auto& p = *view.page;
            out["answer"] = {{"status", p.status},
                             {"enabled", p.enabled ? json(*p.enabled) : json(nullptr)},
                             {"text", p.text},
                             {"edited", p.edited},
                             {"sourceRole", p.sourceRole},
                             {"sourceQuote", p.sourceQuote ? json(*p.sourceQuote) : json(nullptr)},
                             {"hasMore", p.hasMore}};
        }
        return out;
    }
    // Keeps the API base; start() launches the thread.
    LearnedWorker::LearnedWorker(std::string argApiBase, Log& argLog, std::function<void()> argNotify)
        : memberApiBase(std::move(argApiBase)), memberLog(argLog), memberNotify(std::move(argNotify)) {
        memberFetch = [this](const std::string& argBody) { return httpFetch(argBody); };
    }

    // Keeps the replacement exchange; start() launches the thread.
    LearnedWorker::LearnedWorker(Fetch argFetch, Log& argLog, std::function<void()> argNotify)
        : memberFetch(std::move(argFetch)), memberLog(argLog), memberNotify(std::move(argNotify)) {
    }

    // The thread uses this object, so it is joined first.
    LearnedWorker::~LearnedWorker() {
        stop();
    }

    // A thread that cannot be created leaves the worker off; submit() then refuses.
    bool LearnedWorker::start() {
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
                    memberLog.writeFailure("learned_worker_aborted", {}, {}, std::current_exception());
                    abandonAfterAbort();
                }
            });
        } catch (...) {
            memberLog.write("learned_disabled", "reason=worker_start_failed");
            return false;
        }
        memberRunning = true;
        return true;
    }

    // Wakes the thread and joins it; the exchange in flight is bounded by REQUEST_TIMEOUT.
    void LearnedWorker::stop() {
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
    bool LearnedWorker::submit(const LearnedRequest& argRequest) {
        if (LearnedMessages::requestBody(argRequest).empty()) {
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
    void LearnedWorker::cancel(std::uint64_t argGeneration) {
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
    std::optional<LearnedResult> LearnedWorker::takeResult() {
        std::lock_guard lock(memberMutex);
        auto result = std::move(memberResult);
        memberResult.reset();
        return result;
    }

    // One request at a time, as NpcDetailsWorker::run(): a result is kept only when its
    // request was not cancelled or replaced meanwhile, and the owner is notified outside
    // the lock. Building the body, the exchange and reading the answer end as client_error
    // on any exception; what can still escape (a mutex failure) reaches the thread entry,
    // which calls abandonAfterAbort with the generation in flight recorded.
    void LearnedWorker::run() {
        for (;;) {
            std::optional<LearnedRequest> request;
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
            char generationText[24];
            std::snprintf(generationText, sizeof(generationText), "%llu", static_cast<unsigned long long>(generation));

            LearnedResult result;
            try {
                result = LearnedMessages::readResponse(*request, memberFetch(LearnedMessages::requestBody(*request)));
            } catch (...) {
                memberLog.writeFailure("learned_failed", "request_generation=", generationText, std::current_exception());
                result = failure(*request, NpcDetailsState::UNAVAILABLE, "client_error");
            }
            try {
                const auto turns = result.page && !result.page->text.empty() ? 1 : 0;
                memberLog.write("learned_result", std::string("request_generation=") + generationText +
                                                      " state=" + NpcDetailsMessages::stateName(result.state) + " reason=" + result.reason +
                                                      " entries=" + std::to_string(turns));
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
    void LearnedWorker::abandonAfterAbort() noexcept {
        const char* stage = "take";
        try {
            bool deliver = false;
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
                    LearnedResult result;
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
                memberLog.write("learned_recovered", std::string("request_generation=") + generationText +
                                                         (deliver ? " outcome=client_error" : " outcome=none"));
            } catch (...) {
                // The line could not be built; the result is still delivered.
            }
            if (deliver) {
                notifyOwner(generationText);
            }
        } catch (...) {
            memberLog.writeFailure("learned_recovery_error", "stage=", stage, std::current_exception());
        }
    }

    // A throwing notifier is logged; the result stays in the slot until the next takeResult().
    void LearnedWorker::notifyOwner(const char* argGeneration) noexcept {
        if (!memberNotify) {
            return;
        }
        try {
            memberNotify();
        } catch (...) {
            memberLog.writeFailure("learned_notify_failed", "request_generation=", argGeneration, std::current_exception());
        }
    }

    // POST through the shared bounded client with the response cap raised to the
    // route's 64 KiB; no Origin header is sent and no proxy is configured.
    NpcHttpResponse LearnedWorker::httpFetch(const std::string& argBody) const {
        NpcHttpResponse out;
        auto client = makeApiClient(memberApiBase, REQUEST_TIMEOUT);
        client.set_payload_max_length(LearnedMessages::MAX_RESPONSE_BYTES);
        const auto response = client.Post(LearnedMessages::ROUTE, argBody, "application/json");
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
