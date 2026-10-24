// Implements the chat panel's game-independent parts: command parsing, UTF-8 text
// validation, the render snapshot JSON and the ChatWorker that submits a chat turn,
// polls it and cancels it when needed.

#include "chat.h"

#include "json_http.h"
#include "voice.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <system_error>

namespace chim {
    namespace {
        using json = nlohmann::json;

        constexpr auto REQUEST_PATH = "/api/v1/dialogue/request";
        constexpr auto CANCEL_PATH = "/api/v1/dialogue/cancel";
        constexpr auto HTTP_MAX_TIMEOUT = std::chrono::milliseconds(3000);
        constexpr auto POLL_TIMEOUT = std::chrono::milliseconds(2000);
        constexpr int  MAX_POSTS = 3;
        constexpr auto POST_BACKOFF = std::chrono::milliseconds(250);
        constexpr auto REQUEST_BUDGET = std::chrono::milliseconds(8000);
        constexpr auto CANCEL_BUDGET = std::chrono::milliseconds(6000);
        // Status polls are at least this far apart (at most 2 Hz).
        constexpr auto POLL_INTERVAL = std::chrono::milliseconds(500);
        // The server's maximum turn TTL (generation, TTS and playback). The native
        // turn deadline starts before the first POST and is only ever shortened
        // by returned expires_in_ms values.
        constexpr auto          TURN_TTL = std::chrono::milliseconds(180000);
        constexpr std::uint64_t MAX_REVISION = 9007199254740991ULL;
        constexpr std::uint64_t MAX_LOAD_GENERATION = 4294967295ULL;
        constexpr auto          TURN_SCHEMA = "chim.dialogue_turn/1";

        // Returns a string member, or nullptr when it is missing or not a string.
        const std::string* stringMember(const json& argObject, const char* argKey) {
            const auto it = argObject.find(argKey);
            return it != argObject.end() && it->is_string() ? &it->get_ref<const std::string&>() : nullptr;
        }

        // A JSON integer in [1, argMax], or 0 for anything else.
        std::uint64_t positiveInteger(const json& argValue, std::uint64_t argMax) {
            if (argValue.is_number_unsigned()) {
                const auto value = argValue.get<std::uint64_t>();
                return value <= argMax ? value : 0;
            }
            if (argValue.is_number_integer()) {
                const auto value = argValue.get<std::int64_t>();
                return value >= 1 && static_cast<std::uint64_t>(value) <= argMax ? static_cast<std::uint64_t>(value) : 0;
            }
            return 0;
        }

        // A revision member in [1, MAX_REVISION], or 0 when missing or out of range.
        std::uint64_t revisionMember(const json& argObject, const char* argKey) {
            const auto it = argObject.find(argKey);
            return it != argObject.end() ? positiveInteger(*it, MAX_REVISION) : 0;
        }

        // Server codes and statuses copied into logs and UI decisions: 1-40 of A-Z a-z 0-9 _.
        std::string safeCode(const std::string* argCode) {
            if (!argCode || argCode->empty() || argCode->size() > 40 ||
                !std::all_of(argCode->begin(), argCode->end(), [](char c) {
                    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
                })) {
                return {};
            }
            return *argCode;
        }

        // Exact non-negative JSON integer member no greater than argMax.
        bool unsignedMember(const json& argObject, const char* argKey, std::uint64_t argMax, std::uint64_t& argValue) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end()) {
                return false;
            }
            if (it->is_number_unsigned()) {
                argValue = it->get<std::uint64_t>();
            } else if (it->is_number_integer()) {
                const auto value = it->get<std::int64_t>();
                if (value < 0) {
                    return false;
                }
                argValue = static_cast<std::uint64_t>(value);
            } else {
                return false;
            }
            return argValue <= argMax;
        }

        // A reference ID as 8 uppercase hex digits, as the server expects.
        std::string ridHex(std::uint32_t argRid) {
            char buffer[9]{};
            std::snprintf(buffer, sizeof(buffer), "%08X", argRid);
            return buffer;
        }

        // Gateway statuses (502/503/504): the same request may be sent again.
        bool transientStatus(int argStatus) {
            return argStatus == 502 || argStatus == 503 || argStatus == 504;
        }

        // The turn statuses the server can report; any other value means the body is not trusted.
        bool knownTurnStatus(const std::string& argStatus) {
            return argStatus == "capture_pending" || argStatus == "queued" || argStatus == "generating" || argStatus == "ready" ||
                   argStatus == "failed" || argStatus == "cancelled" || argStatus == "replaced" || argStatus == "stale" ||
                   argStatus == "interrupted" || argStatus == "expired";
        }

        // A chim.dialogue_turn/1 body that belongs to one submission.
        struct TurnView {
            std::uint64_t             revision = 0;
            std::string               status;
            std::chrono::milliseconds expiresIn{ 0 };
            std::string               presentation;  // empty, presented or not_presented
            std::string               presentationReason;
            std::string               errorCode;
            bool                      voiced = false;  // reply.speech is present
            bool                      progressive = false;
            std::string               speechStatus;    // empty until speech_delivery, then spoken or not_spoken
            std::string               speechReason;
        };

        // The turn body only if its schema, turn ID, game instance, client, context
        // revision, load generation, target and player text all equal the
        // submission's, and its turn revision equals argKnownRevision (any positive
        // revision while argKnownRevision is 0). Anything else is not this turn.
        std::optional<TurnView> readTurn(const json& argTurn, const ChatSubmission& argSubmission, std::uint64_t argKnownRevision) {
            if (!argTurn.is_object()) {
                return std::nullopt;
            }
            const auto&   ctx = argSubmission.context;
            const auto*   schema = stringMember(argTurn, "schema");
            const auto*   turnId = stringMember(argTurn, "turn_id");
            const auto*   instanceId = stringMember(argTurn, "game_instance_id");
            const auto*   clientId = stringMember(argTurn, "client_id");
            const auto*   targetRid = stringMember(argTurn, "target_rid");
            const auto*   playerText = stringMember(argTurn, "player_text");
            std::uint64_t contextRevision = 0;
            std::uint64_t loadGeneration = 0;
            std::uint64_t expiresIn = 0;
            if (!schema || *schema != TURN_SCHEMA || !turnId || *turnId != argSubmission.turnId || !instanceId || *instanceId != ctx.instanceId ||
                !clientId || *clientId != ctx.clientId || !targetRid || *targetRid != ridHex(argSubmission.targetRid) ||
                !playerText || *playerText != argSubmission.text ||
                !unsignedMember(argTurn, "context_revision", MAX_REVISION, contextRevision) || contextRevision != ctx.revision ||
                !unsignedMember(argTurn, "load_generation", MAX_LOAD_GENERATION, loadGeneration) || loadGeneration != ctx.loadGeneration ||
                !unsignedMember(argTurn, "expires_in_ms", MAX_REVISION, expiresIn)) {
                return std::nullopt;
            }
            TurnView view;
            const auto* mode = stringMember(argTurn, "speech_mode");
            view.progressive = mode && *mode == "segments_v1";
            if (view.progressive != argSubmission.progressiveVoice || (mode && *mode != "segments_v1" && *mode != "single")) {
                return std::nullopt;
            }
            view.voiced = view.progressive;
            view.revision = revisionMember(argTurn, "turn_revision");
            if (view.revision == 0 || (argKnownRevision != 0 && view.revision != argKnownRevision)) {
                return std::nullopt;
            }
            view.status = safeCode(stringMember(argTurn, "status"));
            if (!knownTurnStatus(view.status)) {
                return std::nullopt;
            }
            view.expiresIn = std::chrono::milliseconds((std::min)(expiresIn, static_cast<std::uint64_t>(TURN_TTL.count())));
            const auto presentation = argTurn.find("presentation");
            if (presentation != argTurn.end() && !presentation->is_null()) {
                if (!presentation->is_object()) {
                    return std::nullopt;
                }
                view.presentation = safeCode(stringMember(*presentation, "outcome"));
                view.presentationReason = safeCode(stringMember(*presentation, "reason"));
            }
            const auto error = argTurn.find("error");
            if (error != argTurn.end() && error->is_object()) {
                view.errorCode = safeCode(stringMember(*error, "code"));
            }
            // A voiced reply settles only with a speech_delivery for this exact speech.
            const auto reply = argTurn.find("reply");
            if (reply != argTurn.end() && reply->is_object()) {
                const auto speech = reply->find("speech");
                if (speech != reply->end() && !speech->is_null()) {
                    const auto* speechId = speech->is_object() ? stringMember(*speech, "speech_id") : nullptr;
                    if (!speechId || speechId->empty()) {
                        return std::nullopt;
                    }
                    view.voiced = true;
                    const auto delivery = argTurn.find("speech_delivery");
                    if (delivery != argTurn.end() && !delivery->is_null()) {
                        if (!delivery->is_object()) {
                            return std::nullopt;
                        }
                        const auto* deliveredId = stringMember(*delivery, "speech_id");
                        const auto* deliveredTurn = stringMember(*delivery, "turn_id");
                        const auto  status = safeCode(stringMember(*delivery, "status"));
                        if (!deliveredId || *deliveredId != *speechId || !deliveredTurn || *deliveredTurn != argSubmission.turnId ||
                            (status != "spoken" && status != "not_spoken")) {
                            return std::nullopt;
                        }
                        view.speechStatus = status;
                        view.speechReason = safeCode(stringMember(*delivery, "reason"));
                    }
                }
            }
            return view;
        }

        // The settled outcome of a validated turn, or empty while it is still
        // live. A completed presentation is checked first: it reads expires_in_ms 0.
        std::string terminalOutcome(const TurnView& argView, std::string& argDetail) {
            if (argView.status == "ready") {
                if (argView.voiced) {
                    // A voiced turn settles only with its matching speech delivery,
                    // whatever its text presentation (none, lost, presented or not).
                    if (argView.speechStatus.empty()) {
                        return {};
                    }
                    argDetail = argView.speechReason;
                    return argView.speechStatus;
                }
                if (argView.presentation == "presented" || argView.presentation == "not_presented") {
                    argDetail = argView.presentationReason;
                    return argView.presentation;
                }
                return {};
            }
            if (argView.status == "failed") {
                argDetail = argView.errorCode;
                return "failed";
            }
            if (argView.status == "expired") {
                argDetail = "expired";
                return "timeout";
            }
            if (argView.status == "cancelled" || argView.status == "replaced" || argView.status == "stale" || argView.status == "interrupted") {
                argDetail = argView.status;
                return "ended";
            }
            return {};
        }

        // The time left before argDeadline, capped at argMax and never below 1 ms.
        std::chrono::milliseconds boundedTimeout(std::chrono::steady_clock::time_point argDeadline, std::chrono::milliseconds argMax) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(argDeadline - std::chrono::steady_clock::now());
            // A zero max timeout would mean unbounded in cpp-httplib, so at least 1 ms.
            return (std::max)(std::chrono::milliseconds(1), (std::min)(argMax, left));
        }
    }

    // True when the turn ID starts with the chat prefix.
    bool isChatTurn(std::string_view argTurnId) {
        return argTurnId.size() >= CHAT_TURN_PREFIX.size() && argTurnId.compare(0, CHAT_TURN_PREFIX.size(), CHAT_TURN_PREFIX) == 0;
    }

    // Applies the server's chat text rule while decoding UTF-8 by hand: 1-500 code points,
    // no C0 controls or DEL, and at least one character that is not a plain space.
    // Overlong forms, surrogates, truncated sequences and values above U+10FFFF are rejected.
    bool validChatText(std::string_view argText) {
        std::size_t codePoints = 0;
        bool        visible = false;
        for (std::size_t i = 0; i < argText.size();) {
            const auto    lead = static_cast<unsigned char>(argText[i]);
            std::uint32_t cp = 0;
            std::size_t   length = 0;
            if (lead < 0x80) {
                cp = lead;
                length = 1;
            } else if (lead >= 0xC2 && lead <= 0xDF) {
                cp = lead & 0x1F;
                length = 2;
            } else if (lead >= 0xE0 && lead <= 0xEF) {
                cp = lead & 0x0F;
                length = 3;
            } else if (lead >= 0xF0 && lead <= 0xF4) {
                cp = lead & 0x07;
                length = 4;
            } else {
                return false;
            }
            if (i + length > argText.size()) {
                return false;
            }
            for (std::size_t k = 1; k < length; ++k) {
                const auto next = static_cast<unsigned char>(argText[i + k]);
                if ((next & 0xC0) != 0x80) {
                    return false;
                }
                cp = (cp << 6) | (next & 0x3F);
            }
            // Overlong forms, surrogates and values above U+10FFFF are invalid UTF-8.
            if ((length == 3 && cp < 0x800) || (length == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF)) {
                return false;
            }
            if (cp < 0x20 || cp == 0x7F) {
                return false;
            }
            if (cp != 0x20) {
                visible = true;
            }
            if (++codePoints > MAX_CHAT_TEXT_CODE_POINTS) {
                return false;
            }
            i += length;
        }
        return codePoints > 0 && visible;
    }

    // Parses page commands strictly: only send may carry text and only Open Mic intents carry stateGeneration.
    // Session and state tokens must be positive safe integers. Anything else
    // returns a command with INVALID, which the caller ignores.
    ChatCommand parseChatCommand(std::string_view argJson) {
        ChatCommand command;
        if (argJson.empty() || argJson.size() > MAX_CHAT_COMMAND_BYTES) {
            return command;
        }
        const auto doc = parseBoundedJson(std::string(argJson));
        if (!doc.is_object()) {
            return command;
        }
        for (const auto& item : doc.items()) {
            if (item.key() != "action" && item.key() != "session" && item.key() != "text" && item.key() != "stateGeneration") {
                return command;
            }
        }
        const auto* action = stringMember(doc, "action");
        const auto  session = doc.find("session");
        if (!action || session == doc.end()) {
            return command;
        }
        const auto token = positiveInteger(*session, MAX_CHAT_TOKEN);
        if (token == 0) {
            return command;
        }
        const auto text = doc.find("text");
        const auto state = doc.find("stateGeneration");
        if (*action == "open_mic_arm" || *action == "open_mic_mute" || *action == "open_mic_disarm") {
            if (doc.size() != 3 || text != doc.end() || state == doc.end()) { return command; }
            command.stateGeneration = positiveInteger(*state, MAX_CHAT_TOKEN);
            if (command.stateGeneration == 0) { return ChatCommand{}; }
            command.action = *action == "open_mic_arm" ? ChatAction::OPEN_MIC_ARM : ChatAction::OPEN_MIC_DISARM;
            if (*action == "open_mic_mute") { command.action = ChatAction::OPEN_MIC_MUTE; }
            command.session = token;
            return command;
        }
        if (state != doc.end()) { return command; }
        if (*action == "send") {
            const auto* value = stringMember(doc, "text");
            if (!value || !validChatText(*value)) {
                return command;
            }
            command.text = *value;
            command.action = ChatAction::SEND;
        } else if (*action == "cancel" && text == doc.end()) {
            command.action = ChatAction::CANCEL;
        } else if (*action == "close" && text == doc.end()) {
            command.action = ChatAction::CLOSE;
        } else {
            return command;
        }
        command.session = token;
        return command;
    }

    // Builds the full snapshot the page renders: session, revision, target, status, message,
    // history and button states. The page script reads these key names, so they must not change.
    std::string renderChatJson(const ChatView& argView) {
        json messages = json::array();
        for (const auto& line : argView.lines) {
            messages.push_back({
                { "id", line.id },
                { "role", line.npc ? "npc" : "player" },
                { "speaker", line.speaker },
                { "text", line.text },
            });
            if (!line.npc && line.fromVoice) {
                messages.back()["input"] = "voice";
            }
            if (!line.segments.empty()) {
                messages.back()["segments"] = json::parse(narrationDisplayJson(line.segments));
            }
        }
        json target = nullptr;
        if (argView.hasTarget) {
            target = { { "rid", ridHex(argView.targetRid) }, { "name", argView.targetName } };
        }
        return dumpJson({
            { "session", argView.session },
            { "revision", argView.revision },
            { "visible", argView.visible },
            { "target", target },
            { "status", argView.status },
            { "message", argView.message },
            { "messages", messages },
            { "canSend", argView.canSend },
            { "canCancel", argView.canCancel },
            { "voiceInput", {{"busy", argView.voiceInput.busy}, {"state", argView.voiceInput.state}, {"reason", argView.voiceInput.reason}} },
            { "openMic", {{"permitted", argView.openMic.permitted}, {"configured", argView.openMic.configured},
                {"armed", argView.openMic.armed}, {"muted", argView.openMic.muted}, {"canArm", argView.openMic.canArm},
                {"captureAutomatic", argView.openMic.captureAutomatic}, {"generation", argView.openMic.generation},
                {"threshold", argView.openMic.threshold}, {"endDelayMs", argView.openMic.endDelayMs}, {"muteKey", argView.openMic.muteKey},
                {"state", argView.openMic.state}, {"reason", argView.openMic.reason}} },
        });
    }

    // Stores the settings and the result callback; start() launches the worker.
    ChatWorker::ChatWorker(std::string argApiBase, Log& argLog, std::function<void(const ChatResult&)> argNotify) :
        memberApiBase(std::move(argApiBase)),
        memberLog(argLog),
        memberNotify(std::move(argNotify)) {}

    // Stops and joins the worker before the callback's owner goes away.
    ChatWorker::~ChatWorker() {
        stop();
    }

    // Starts the worker once; a thread creation failure is logged and returns false.
    bool ChatWorker::start() {
        if (memberWorker.joinable()) {
            return true;
        }
        memberStopping = false;
        try {
            // The thread entry catches any exception escaping run(); recovery can still
            // terminate in MSVC Debug builds (see abandonAfterAbort). An
            // aborted worker closes submit() and settles the submission it still owned.
            memberWorker = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    memberStopping = true;
                    memberLog.writeFailure("chat_worker_aborted", {}, {}, std::current_exception());
                    abandonAfterAbort();
                }
            });
        } catch (const std::system_error& e) {
            memberLog.write("chat_worker_start_failed", "code=" + std::to_string(e.code().value()));
            return false;
        }
        return true;
    }

    // Sets the stop flag under the mutex, wakes the worker and joins it. An HTTP exchange
    // in progress finishes first; each one is bounded.
    void ChatWorker::stop() {
        if (!memberWorker.joinable()) {
            return;
        }
        {
            std::lock_guard lock(memberMutex);
            memberStopping = true;
        }
        memberCv.notify_all();
        memberWorker.join();
        memberLog.write("chat_worker_stopped");
    }

    // Accepts a new submission only when no other one is in progress and the worker is running.
    bool ChatWorker::submit(ChatSubmission argSubmission) {
        argSubmission.progressiveVoice = memberProgressiveVoice;
        {
            std::lock_guard lock(memberMutex);
            if (memberJob || memberStopping || !memberWorker.joinable()) {
                return false;
            }
            memberJob = Job{ std::move(argSubmission), false };
        }
        memberCv.notify_all();
        return true;
    }

    // Marks the current submission as cancelled if it has this turn ID, then wakes the worker; never waits.
    void ChatWorker::cancel(const std::string& argTurnId) {
        {
            std::lock_guard lock(memberMutex);
            if (!memberJob || memberJob->submission.turnId != argTurnId) {
                return;
            }
            memberJob->cancelled = true;
        }
        memberCv.notify_all();
    }

    // True when the worker is stopping or this submission was cancelled locally.
    bool ChatWorker::cancelled(const std::string& argTurnId) {
        std::lock_guard lock(memberMutex);
        return memberStopping || (memberJob && memberJob->submission.turnId == argTurnId && memberJob->cancelled);
    }

    // True only when this submission was cancelled locally, not merely because the worker is stopping.
    bool ChatWorker::cancelRequested(const std::string& argTurnId) {
        std::lock_guard lock(memberMutex);
        return memberJob && memberJob->submission.turnId == argTurnId && memberJob->cancelled;
    }

    // Sleeps up to argWait, waking early on a cancellation of this submission or on stop.
    bool ChatWorker::waitCancelled(const std::string& argTurnId, std::chrono::milliseconds argWait) {
        std::unique_lock lock(memberMutex);
        return memberCv.wait_for(lock, argWait, [&]() { return memberStopping.load() || (memberJob && memberJob->submission.turnId == argTurnId && memberJob->cancelled); });
    }

    // Sleeps up to argWait, waking early only on stop.
    bool ChatWorker::waitStopping(std::chrono::milliseconds argWait) {
        std::unique_lock lock(memberMutex);
        return memberCv.wait_for(lock, argWait, [&]() { return memberStopping.load(); });
    }

    // Passes a result to the owner; any exception from the callback is logged so it never ends the worker.
    void ChatWorker::notify(ChatResult argResult) {
        try {
            memberNotify(argResult);
        } catch (...) {
            memberLog.writeFailure("chat_notify_error", "turn_id=", argResult.turnId, std::current_exception());
        }
    }

    // Worker loop: waits for a submission and follows it to the end. If processing throws
    // any exception before the result was reported, the turn may exist on the server, so
    // it is cancelled (when it was posted) and settled as unreachable. The recovery runs
    // after the handler; its log lines, cancel and notify do not throw, the slot is
    // cleared first, the turn ID is moved rather than copied and "unreachable" fits the
    // short-string buffer, so in the Release build the result normally needs no
    // allocation. Recovery is best effort: a Debug build, a real out-of-memory failure
    // or a failing mutex can still stop the owner from being told. Copying the submission
    // out of the slot can still fail before processing starts; that reaches the thread
    // entry with the slot still held.
    void ChatWorker::run() {
        while (true) {
            ChatSubmission submission;
            {
                std::unique_lock lock(memberMutex);
                memberCv.wait(lock, [this]() { return memberStopping.load() || memberJob.has_value(); });
                if (memberStopping) {
                    return;
                }
                submission = memberJob->submission;
            }
            Progress           progress;
            std::exception_ptr error;
            try {
                process(submission, progress);
            } catch (...) {
                error = std::current_exception();
            }
            if (!error) {
                continue;
            }
            memberLog.writeFailure("chat_worker_error", "turn_id=", submission.turnId, error);
            if (progress.settled) {
                continue;
            }
            // The outcome is unknown; the turn may exist on the server. Cancel
            // the original submission (bounded) before the job is dropped.
            if (progress.posted && !memberStopping) {
                try {
                    sendCancel(submission);
                } catch (...) {
                    memberLog.writeFailure("chat_cancel_error", "turn_id=", submission.turnId, std::current_exception());
                }
            }
            {
                std::lock_guard lock(memberMutex);
                if (memberJob && memberJob->submission.turnId == submission.turnId) {
                    memberJob.reset();
                }
            }
            ChatResult result;
            result.turnId = std::move(submission.turnId);
            result.outcome = "unreachable";
            notify(std::move(result));
        }
    }

    // Recovery after the worker loop ended with an exception. Under the worker mutex it sets
    // the stop flag and takes the held submission, so a racing submit() either failed while
    // the slot was held or sees the flag; whoever clears the slot reports it, so the owner
    // gets one settled result. The taken submission is settled as unreachable, the same
    // outcome as a failed process(). No HTTP runs here: the loop can only end this way
    // outside process(), either before the submission was posted, or in run()'s recovery
    // after its bounded cancellation was already attempted; a turn the server still holds
    // ends with the server's turn TTL. Every step, including building the result, runs inside
    // one catch-all, so ordinary throwing setup or settlement is caught. That is not a
    // no-terminate guarantee: in MSVC Debug builds the noexcept std::string move allocates a
    // container proxy and calls std::terminate if that allocation fails, and the
    // optional<Job> swap and the ChatResult move both hit it, so Debug chat recovery can
    // still terminate inside the library. If the mutex fails (stage=take), the
    // submission stays held; if the result cannot be built (stage=settle), the owner is not
    // told. Either is logged, and the stop flag is set regardless, so submit() stays closed.
    void ChatWorker::abandonAfterAbort() noexcept {
        const char* stage = "take";
        try {
            std::optional<Job> job;
            {
                std::lock_guard lock(memberMutex);
                memberStopping = true;
                job.swap(memberJob);
            }
            if (!job) {
                return;
            }
            stage = "settle";
            try {
                memberLog.write("chat_worker_recovered", "turn_id=" + job->submission.turnId + " outcome=unreachable");
            } catch (...) {
                // The line could not be built; the result below is still delivered.
            }
            ChatResult result;
            result.turnId = std::move(job->submission.turnId);
            result.outcome = "unreachable";
            notify(std::move(result));
        } catch (...) {
            memberStopping = true;
            memberLog.writeFailure("chat_recovery_error", "stage=", stage, std::current_exception());
        }
    }

    // Follows one submission: posts it with bounded retries, reports the accepted turn, then
    // polls it until a terminal state, a local cancellation or the turn deadline. Every exit
    // settles exactly once, and a turn the server may still hold is cancelled with its
    // original fences.
    void ChatWorker::process(const ChatSubmission& argSubmission, Progress& argProgress) {
        const auto& id = argSubmission.turnId;
        const auto  fields = "turn_id=" + id;
        ChatResult  result;
        result.turnId = id;
        const auto settle = [&]() {
            memberLog.write("chat_settled", fields + " outcome=" + result.outcome + (result.detail.empty() ? std::string() : " detail=" + result.detail));
            {
                std::lock_guard lock(memberMutex);
                memberJob.reset();
            }
            argProgress.settled = true;
            notify(result);
        };

        if (cancelled(id)) {
            // Never sent: nothing exists on the server.
            result.outcome = "cancelled";
            settle();
            return;
        }

        const auto& ctx = argSubmission.context;
        json request = {
             { "turn_id", id },
             { "client_id", ctx.clientId },
             { "game_instance_id", ctx.instanceId },
             { "context_revision", ctx.revision },
             { "load_generation", ctx.loadGeneration },
             { "target_rid", ridHex(argSubmission.targetRid) },
             { "text", argSubmission.text },
        };
        if (argSubmission.progressiveVoice) {
            request["speech_mode"] = "segments_v1";
        } else {
            request["presentation_format"] = "narration_voice_v1";
        }
        const auto serialized = dumpJson(request);

        // One turn deadline for the whole submission, anchored before the first
        // POST. A returned expires_in_ms is applied from the start of the request
        // that carried it, so network transit never extends it; it only shrinks.
        const auto start = std::chrono::steady_clock::now();
        auto       turnDeadline = start + TURN_TTL;
        const auto shorten = [&](std::chrono::steady_clock::time_point argRequestStart, const TurnView& argView) {
            turnDeadline = (std::min)(turnDeadline, argRequestStart + argView.expiresIn);
        };

        // The same bytes are re-sent at most MAX_POSTS times on a transport
        // error or 502/503/504 (the server answers an identical retry with 200),
        // but never after a local cancellation or while stopping.
        const auto              deadline = start + REQUEST_BUDGET;
        std::optional<TurnView> ack;
        bool                    ackMismatch = false;
        for (int attempt = 1; attempt <= MAX_POSTS; ++attempt) {
            const auto requestStart = std::chrono::steady_clock::now();
            auto       client = makeApiClient(memberApiBase, boundedTimeout(deadline, HTTP_MAX_TIMEOUT));
            argProgress.posted = true;
            const auto response = client.Post(REQUEST_PATH, serialized, "application/json");
            const auto attemptField = " attempt=" + std::to_string(attempt);
            if (response && (response->status == 200 || response->status == 201)) {
                const auto doc = parseBoundedJson(response->body);
                const auto turn = doc.is_object() ? doc.find("turn") : doc.end();
                if (turn != doc.end()) {
                    ack = readTurn(*turn, argSubmission, 0);
                }
                if (ack) {
                    shorten(requestStart, *ack);
                    result.turnRevision = ack->revision;
                    memberLog.write("chat_request_accepted", fields + attemptField + " http_status=" + std::to_string(response->status) +
                                                            " turn_revision=" + std::to_string(ack->revision) + " status=" + ack->status);
                } else {
                    ackMismatch = true;
                    memberLog.write("chat_request_ack_mismatch", fields + attemptField + " http_status=" + std::to_string(response->status));
                }
                break;
            }
            if (response && !transientStatus(response->status)) {
                const auto doc = parseBoundedJson(response->body);
                if (doc.is_object()) {
                    const auto error = doc.find("error");
                    if (error != doc.end() && error->is_object()) {
                        result.detail = safeCode(stringMember(*error, "code"));
                    } else {
                        result.detail = safeCode(stringMember(doc, "error"));
                    }
                }
                if (response->status == 429) {
                    result.outcome = "refused_rate";
                } else if (response->status == 409) {
                    result.outcome = "refused_stale";
                } else {
                    result.outcome = "refused";
                }
                memberLog.write("chat_request_refused", fields + attemptField + " http_status=" + std::to_string(response->status));
                settle();
                return;
            }
            memberLog.write("chat_request_failed", fields + attemptField +
                                                  (response ? " http_status=" + std::to_string(response->status) : " error=" + httplib::to_string(response.error())));
            if (attempt == MAX_POSTS || deadline - std::chrono::steady_clock::now() < POST_BACKOFF + std::chrono::milliseconds(200)) {
                break;
            }
            // Interruptible backoff: a cancellation or stop ends the retries.
            if (waitCancelled(id, POST_BACKOFF)) {
                memberLog.write("chat_request_retry_stopped", fields + attemptField + (memberStopping ? " reason=stopping" : " reason=cancelled"));
                break;
            }
        }

        if (!ack) {
            // No valid acknowledgement, so no revision is reported. The server may
            // still hold this turn under its original ID and fences: cancel that
            // original submission best-effort and never resubmit it.
            if (!memberStopping) {
                sendCancel(argSubmission);
            }
            if (cancelRequested(id)) {
                result.outcome = "cancelled";
                result.detail.clear();
            } else if (ackMismatch) {
                result.outcome = "failed";
                result.detail = "invalid_ack";
            } else {
                result.outcome = "unreachable";
            }
            settle();
            return;
        }
        {
            // Reported even when cancelled meanwhile, so the owner can fence the
            // revision locally; the cancellation below still wins.
            ChatResult acceptedResult;
            acceptedResult.stage = ChatResult::Stage::ACCEPTED;
            acceptedResult.turnId = id;
            acceptedResult.turnRevision = result.turnRevision;
            notify(std::move(acceptedResult));
        }

        // Polls only this live turn, at most twice per second, until a terminal
        // state, a local cancellation or the turn deadline.
        std::string outcome;
        std::string detail;
        if (!cancelled(id)) {
            outcome = terminalOutcome(*ack, detail);
        }
        bool pollFailureLogged = false;
        bool pollMismatchLogged = false;
        while (outcome.empty()) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(turnDeadline - std::chrono::steady_clock::now());
            if (waitCancelled(id, (std::max)(std::chrono::milliseconds(0), (std::min)(POLL_INTERVAL, left)))) {
                break;
            }
            if (std::chrono::steady_clock::now() >= turnDeadline) {
                break;
            }
            const auto pollStart = std::chrono::steady_clock::now();
            auto       client = makeApiClient(memberApiBase, boundedTimeout(turnDeadline, POLL_TIMEOUT));
            const auto response = client.Get("/api/v1/dialogue/turns/" + id);
            if (!response || response->status != 200) {
                if (!pollFailureLogged) {
                    pollFailureLogged = true;
                    memberLog.write("chat_poll_failed", fields + (response ? " http_status=" + std::to_string(response->status) : " error=" + httplib::to_string(response.error())));
                }
                continue;
            }
            auto view = readTurn(parseBoundedJson(response->body), argSubmission, result.turnRevision);
            if (!view) {
                if (!pollMismatchLogged) {
                    pollMismatchLogged = true;
                    memberLog.write("chat_poll_mismatch", fields);
                }
                continue;
            }
            if (view->progressive && view->status == "ready") {
                const auto linesResponse = client.Get("/api/v1/dialogue/turns/" + id + "/speeches");
                if (!linesResponse || linesResponse->status != 200) {
                    continue;
                }
                const auto list = parseBoundedJson(linesResponse->body);
                if (!list.is_object() || !list.contains("turn") || !list.contains("speeches") ||
                    !list["speeches"].is_array() || list["speeches"].empty() || list["speeches"].size() > 8 ||
                    !list.contains("generation_complete") || list["generation_complete"] != true) {
                    continue;
                }
                const auto confirmed = readTurn(list["turn"], argSubmission, result.turnRevision);
                if (!confirmed || !confirmed->progressive || confirmed->status != "ready") {
                    continue;
                }
                bool allSpoken = true;
                std::vector<std::string> ids;
                for (const auto& line : list["speeches"]) {
                    const auto* speechId = line.is_object() ? stringMember(line, "speech_id") : nullptr;
                    const auto receipt = line.is_object() ? line.find("delivery") : line.end();
                    if (!speechId || !validSpeechId(*speechId) || std::find(ids.begin(), ids.end(), *speechId) != ids.end() ||
                        receipt == line.end() || !receipt->is_object()) {
                        allSpoken = false;
                        break;
                    }
                    const auto* deliveredId = stringMember(*receipt, "speech_id");
                    const auto* deliveredTurn = stringMember(*receipt, "turn_id");
                    const auto* deliveredStatus = stringMember(*receipt, "status");
                    if (!deliveredId || *deliveredId != *speechId || !deliveredTurn || *deliveredTurn != id ||
                        !deliveredStatus || *deliveredStatus != "spoken") {
                        allSpoken = false;
                        break;
                    }
                    ids.push_back(*speechId);
                }
                if (allSpoken) {
                    view->speechStatus = "spoken";
                }
            }
            shorten(pollStart, *view);
            outcome = terminalOutcome(*view, detail);
        }

        if (cancelRequested(id) && outcome.empty()) {
            result.outcome = "cancelled";
            if (!memberStopping) {
                sendCancel(argSubmission);
            }
        } else if (outcome.empty()) {
            // Stopping, or the deadline passed with the turn still live.
            result.outcome = memberStopping ? "cancelled" : "timeout";
            if (!memberStopping) {
                sendCancel(argSubmission);
            }
        } else {
            result.outcome = outcome;
            result.detail = detail;
        }
        settle();
    }

    // Posts the cancellation of the original submission with bounded retries. It is
    // best-effort: every outcome is only logged, and a stop ends the retries.
    void ChatWorker::sendCancel(const ChatSubmission& argSubmission) {
        const auto& ctx = argSubmission.context;
        const auto  fields = "turn_id=" + argSubmission.turnId;
        const auto  serialized = dumpJson({
             { "turn_id", argSubmission.turnId },
             { "client_id", ctx.clientId },
             { "game_instance_id", ctx.instanceId },
             { "context_revision", ctx.revision },
             { "load_generation", ctx.loadGeneration },
        });
        const auto deadline = std::chrono::steady_clock::now() + CANCEL_BUDGET;
        for (int attempt = 1; attempt <= MAX_POSTS; ++attempt) {
            auto       client = makeApiClient(memberApiBase, boundedTimeout(deadline, HTTP_MAX_TIMEOUT));
            const auto response = client.Post(CANCEL_PATH, serialized, "application/json");
            const auto attemptField = " attempt=" + std::to_string(attempt);
            if (response && !transientStatus(response->status)) {
                const auto doc = parseBoundedJson(response->body);
                if (response->status == 200) {
                    // Logged as cancelled only when the server confirms this exact turn.
                    const auto  confirmed = doc.is_object() ? doc.find("cancelled") : doc.end();
                    const auto  turn = doc.is_object() ? doc.find("turn") : doc.end();
                    const auto* turnId = turn != doc.end() && turn->is_object() ? stringMember(*turn, "turn_id") : nullptr;
                    const bool  ok = confirmed != doc.end() && confirmed->is_boolean() && confirmed->get<bool>() && turnId && *turnId == argSubmission.turnId;
                    const auto  previous = ok ? safeCode(stringMember(doc, "previous_status")) : std::string();
                    memberLog.write(ok ? "chat_cancel_posted" : "chat_cancel_unconfirmed",
                        fields + attemptField + " http_status=200" + (previous.empty() ? std::string() : " previous_status=" + previous));
                } else {
                    const auto code = doc.is_object() ? safeCode(stringMember(doc, "error")) : std::string();
                    memberLog.write("chat_cancel_refused", fields + attemptField + " http_status=" + std::to_string(response->status) + (code.empty() ? std::string() : " error=" + code));
                }
                return;
            }
            memberLog.write("chat_cancel_failed", fields + attemptField +
                                                 (response ? " http_status=" + std::to_string(response->status) : " error=" + httplib::to_string(response.error())));
            if (attempt == MAX_POSTS || deadline - std::chrono::steady_clock::now() < POST_BACKOFF + std::chrono::milliseconds(200)) {
                return;
            }
            if (waitStopping(POST_BACKOFF)) {
                return;
            }
        }
    }
}
