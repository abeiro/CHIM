// Fenced PTT lifecycle and exact S82 job wire; all capture/encoding/HTTP stays off the game thread.
#include "features/voiceinput/VoiceInput.h"
#include "chat.h"
#include "json_http.h"
#include <algorithm>
#include <cstdio>
#include <limits>

namespace chim {
    namespace {
        using json = nlohmann::json;
        constexpr auto BASE = "/api/v1/media/transcriptions";
        constexpr auto HTTP_BUDGET = std::chrono::milliseconds(2000);
        constexpr auto POLL_INTERVAL = std::chrono::milliseconds(500);
        constexpr std::size_t MAX_PCM = 960000;
        constexpr std::size_t MIN_PCM = 8000;

        // Canonical lowercase instance/client IDs; metadata never comes from the page.
        bool hexId(const std::string& value) {
            return value.size() == 32 && std::all_of(value.begin(), value.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            });
        }

        // A caller cannot allocate/submit an unbounded or unfenced recording slot.
        bool validRequest(const TranscriptionRequest& request) {
            return request.id.size() == 36 && request.id.substr(0, 4) == "stt_" && hexId(request.id.substr(4))
                && hexId(request.context.instanceId) && hexId(request.context.clientId) && request.context.ready
                && request.context.revision > 0 && request.context.revision <= MAX_CHAT_TOKEN
                && request.targetRid != 0 && request.session > 0 && request.session <= MAX_CHAT_TOKEN
                && request.generation > 0 && request.generation <= MAX_CHAT_TOKEN;
        }

        // The timestamp is assigned once after release and reused verbatim for cancellation/echo checking.
        json envelope(const TranscriptionRequest& request) {
            char rid[9]{};
            std::snprintf(rid, sizeof(rid), "%08X", request.targetRid);
            return {{"transcription_id", request.id}, {"game_instance_id", request.context.instanceId},
                {"client_id", request.context.clientId}, {"context_revision", request.context.revision},
                {"load_generation", request.context.loadGeneration}, {"capture_token", request.generation},
                {"session", request.session}, {"target_rid", rid}, {"issued_at_ms", request.issuedAtMs}};
        }

        // Writes explicit little-endian bytes, independent of host packing/alignment.
        void little(std::vector<std::uint8_t>& bytes, std::uint32_t value, unsigned count) {
            for (unsigned i = 0; i < count; ++i) {
                bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
            }
        }

        // Only canonical mono16k PCM16 is emitted; no codec/file/cache dependency.
        std::string encodedWav(const std::vector<std::uint8_t>& pcm) {
            if (pcm.size() < MIN_PCM || pcm.size() > MAX_PCM || pcm.size() % 2 != 0) {
                return {};
            }
            std::vector<std::uint8_t> bytes{'R','I','F','F'};
            little(bytes, static_cast<std::uint32_t>(pcm.size() + 36), 4);
            bytes.insert(bytes.end(), {'W','A','V','E','f','m','t',' '});
            little(bytes, 16, 4);
            little(bytes, 1, 2);
            little(bytes, 1, 2);
            little(bytes, 16000, 4);
            little(bytes, 32000, 4);
            little(bytes, 2, 2);
            little(bytes, 16, 2);
            bytes.insert(bytes.end(), {'d','a','t','a'});
            little(bytes, static_cast<std::uint32_t>(pcm.size()), 4);
            bytes.insert(bytes.end(), pcm.begin(), pcm.end());
            constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string encoded;
            encoded.reserve(4 * ((bytes.size() + 2) / 3));
            for (std::size_t i = 0; i < bytes.size(); i += 3) {
                const auto left = bytes.size() - i;
                const std::uint32_t value = (std::uint32_t(bytes[i]) << 16)
                    | (left > 1 ? std::uint32_t(bytes[i + 1]) << 8 : 0) | (left > 2 ? bytes[i + 2] : 0);
                encoded += alphabet[(value >> 18) & 63];
                encoded += alphabet[(value >> 12) & 63];
                encoded += left > 1 ? alphabet[(value >> 6) & 63] : '=';
                encoded += left > 2 ? alphabet[value & 63] : '=';
            }
            return encoded;
        }

        // Match STT's Unicode whitespace rule without changing the established typed-chat validator.
        // The shared validator already checked UTF-8, codepoint count and C0/DEL before this bounded scan.
        bool validTranscript(std::string_view text) {
            if (text.size() > 2000 || !validChatText(text)) {
                return false;
            }
            constexpr std::string_view spaces[] = {
                "\xC2\x85", "\xC2\xA0", "\xE1\x9A\x80", "\xE2\x80\x80", "\xE2\x80\x81", "\xE2\x80\x82",
                "\xE2\x80\x83", "\xE2\x80\x84", "\xE2\x80\x85", "\xE2\x80\x86", "\xE2\x80\x87", "\xE2\x80\x88",
                "\xE2\x80\x89", "\xE2\x80\x8A", "\xE2\x80\xA8", "\xE2\x80\xA9", "\xE2\x80\xAF", "\xE2\x81\x9F", "\xE3\x80\x80"
            };
            for (std::size_t offset = 0; offset < text.size();) {
                if (text[offset] == ' ') {
                    ++offset;
                    continue;
                }
                bool whitespace = false;
                for (const auto space : spaces) {
                    if (text.compare(offset, space.size(), space) == 0) {
                        offset += space.size();
                        whitespace = true;
                        break;
                    }
                }
                if (!whitespace) {
                    return true;
                }
            }
            return false;
        }

        // Status and transcript are accepted only with the complete exact original metadata echo.
        // Valid text is unusable when even one original fence or job ID differs.
        TranscriptionReply reply(int status, const std::string& body, const TranscriptionRequest& request) {
            if ((status != 200 && status != 202) || body.size() > 16384) {
                return {};
            }
            const auto doc = parseBoundedJson(body);
            if (!doc.is_object() || doc.size() != 4 || !doc.contains("request") || doc["request"] != envelope(request)
                || !doc.contains("state") || !doc["state"].is_string() || !doc.contains("reason") || !doc["reason"].is_string()
                || !doc.contains("text")) {
                return {};
            }
            const auto state = doc["state"].get<std::string>();
            if (state == "ready") {
                if (!doc["text"].is_string()) {
                    return {};
                }
                const auto text = doc["text"].get<std::string>();
                if (!validTranscript(text)) {
                    return {};
                }
                return {state, text};
            }
            if ((state != "queued" && state != "running" && state != "failed" && state != "cancelled") || !doc["text"].is_null()) {
                return {};
            }
            return {state, {}};
        }
    }

    // Merely stores a trusted loopback API base; never contacts a recognizer directly.
    TranscriptionHttp::TranscriptionHttp(std::string argApiBase) : apiBase(std::move(argApiBase)) {}

    // Readiness checks configuration/storage/worker presence only, with no input or provider call.
    bool TranscriptionHttp::ready() {
        auto client = makeApiClient(apiBase, HTTP_BUDGET);
        const auto response = client.Get((std::string(BASE) + "/readiness").c_str());
        if (!response || response->status != 200 || response->body.size() > 16384) {
            return false;
        }
        const auto doc = parseBoundedJson(response->body);
        return doc.is_object() && doc.size() == 2 && doc.contains("ready") && doc["ready"].is_boolean()
            && doc["ready"] == true && doc.contains("reason") && doc["reason"] == "ready";
    }

    // One bounded upload, with no timeout/unknown-outcome retry.
    TranscriptionReply TranscriptionHttp::submit(const TranscriptionRequest& request, const std::vector<std::uint8_t>& pcm) {
        if (!validRequest(request) || request.issuedAtMs == 0 || request.issuedAtMs > MAX_CHAT_TOKEN) {
            return {};
        }
        // Enforce local bounds before constructing an HTTP request.
        auto doc = envelope(request);
        const auto audio = encodedWav(pcm);
        if (audio.empty()) {
            return {};
        }
        doc["audio"] = audio;
        const auto body = dumpJson(doc);
        if (body.size() > 1310720) {
            return {};
        }
        auto client = makeApiClient(apiBase, HTTP_BUDGET);
        const auto response = client.Post(BASE, body, "application/json");
        return response ? reply(response->status, response->body, request) : TranscriptionReply{};
    }

    // The remaining local lifetime also bounds the final HTTP poll.
    TranscriptionReply TranscriptionHttp::poll(const TranscriptionRequest& request, std::chrono::milliseconds budget) {
        if (!validRequest(request) || request.issuedAtMs == 0 || request.issuedAtMs > MAX_CHAT_TOKEN || budget.count() < 1) {
            return {};
        }
        auto client = makeApiClient(apiBase, (std::min)(budget, HTTP_BUDGET));
        const auto response = client.Get((std::string(BASE) + "/" + request.id).c_str());
        return response ? reply(response->status, response->body, request) : TranscriptionReply{};
    }

    // The original issue time/fences form an expiring cancellation tombstone if upload admission raced cancellation.
    void TranscriptionHttp::cancel(const TranscriptionRequest& request) {
        if (!validRequest(request) || request.issuedAtMs == 0 || request.issuedAtMs > MAX_CHAT_TOKEN) {
            return;
        }
        auto client = makeApiClient(apiBase, HTTP_BUDGET);
        client.Post((std::string(BASE) + "/" + request.id + "/cancel").c_str(), dumpJson(envelope(request)), "application/json");
    }

    // Standard clock implementations are replaceable for lifecycle/TTL probes.
    std::chrono::steady_clock::time_point VoiceClock::now() const {
        return std::chrono::steady_clock::now();
    }

    // No capture-start timestamp is reused after a long press; the server admits a fresh release only.
    std::uint64_t VoiceClock::unixMs() const {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    }

    // Dependencies and callback are fixed before either worker starts.
    VoiceInput::VoiceInput(AudioCapture& argCapture, TranscriptionTransport& argTransport, const VoiceClock& argClock,
        std::function<bool()> argPulse, std::function<bool()> argForeground, VoiceOutputGate* argOutput) : capture(argCapture), transport(argTransport),
        clock(argClock), output(argOutput), pulse(std::move(argPulse)), foreground(std::move(argForeground)) {}

    // Only external/test shutdown calls this; the plugin keeps its owner for process lifetime.
    VoiceInput::~VoiceInput() {
        stop();
    }

    // Shared by active native checks and final-result consumption, so every fence has the same cut-off.
    bool VoiceInput::sameOwner(const TranscriptionRequest& expected, const TranscriptionRequest& observed) {
        return validRequest(expected) && expected.id == observed.id && expected.session == observed.session
            && expected.mode == observed.mode && expected.outputRevision == observed.outputRevision
            && (expected.mode != VoiceInputMode::AUTO || (expected.automatic.arm == observed.automatic.arm
                && expected.automatic.threshold == observed.automatic.threshold && expected.automatic.endDelayMs == observed.automatic.endDelayMs
                && expected.automatic.deadline == observed.automatic.deadline))
            && expected.generation == observed.generation && expected.targetRid == observed.targetRid
            && observed.context.ready && expected.context.instanceId == observed.context.instanceId
            && expected.context.clientId == observed.context.clientId && expected.context.revision == observed.context.revision
            && expected.context.loadGeneration == observed.context.loadGeneration;
    }

    // Partial startup is joined here on the plugin-load thread, never a game callback.
    bool VoiceInput::start() {
        std::unique_lock lock(mutex);
        if (running || worker.joinable() || watcher.joinable()) {
            return false;
        }
        stopping = false;
        automaticWatch = false;
        try {
            worker = std::thread([this]() { run(); });
            watcher = std::thread([this]() { watch(); });
            running = true;
        } catch (...) {
            stopping = true;
            cv.notify_all();
            // Joining while holding mutex would deadlock a partially started worker.
            lock.unlock();
            stop();
            return false;
        }
        return true;
    }

    // Not under loader lock. Synchronous bad-driver calls may prevent a hard cleanup deadline.
    void VoiceInput::stop() {
        stopping = true;
        cancelled = true;
        cv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
        if (watcher.joinable()) {
            watcher.join();
        }
        std::lock_guard lock(mutex);
        running = false;
        job.reset();
        result.reset();
        if (!blocked) {
            status = "idle";
            reason.clear();
        }
    }

    // Reserves exactly one generation; slot ownership lasts through result consumption and device cleanup.
    bool VoiceInput::begin(TranscriptionRequest request) {
        if (request.mode == VoiceInputMode::AUTO && (!request.automatic.valid() || clock.now() >= request.automatic.deadline
            || request.automatic.deadline - clock.now() > std::chrono::seconds(120))) { return false; }
        std::lock_guard lock(mutex);
        if (!running || stopping || blocked || job || result || !validRequest(request) || request.issuedAtMs != 0 || !outputCurrent(request)) {
            return false;
        }
        released = false;
        releaseNs = 0;
        cancelled = false;
        discardJob = false;
        status = "starting";
        reason.clear();
        job = std::move(request);
        cv.notify_all();
        return true;
    }

    // A release before the device started remains latched for that same generation.
    void VoiceInput::release() {
        std::int64_t expected = 0;
        const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        releaseNs.compare_exchange_strong(expected, (std::max)(std::int64_t(1), now));
        released = true;
        cv.notify_all();
    }

    // Suppression is immediate; audio/server cleanup happens independently afterward.
    void VoiceInput::cancel() {
        cancelled = true;
        std::lock_guard lock(mutex);
        // begin() may have held this mutex while cancellation arrived; do not let its reset erase the stop intent.
        cancelled = true;
        if (job) {
            status = "cancelling";
        }
        if (result) {
            result->text.clear();
            result->reason = "cancelled";
        }
        cv.notify_all();
    }

    // Match under the same lock as admission; no delayed write can reach a replacement job.
    bool VoiceInput::cancelOwner(const TranscriptionRequest& expected) {
        std::lock_guard lock(mutex);
        if ((!job || !sameOwner(expected, *job)) && (!result || !sameOwner(expected, result->request))) { return false; }
        cancelled = true;
        if (job) { status = "cancelling"; }
        if (result) { result->text.clear(); result->reason = "cancelled"; }
        cv.notify_all();
        return true;
    }

    // A draining job keeps the slot until the device/HTTP returned, then publishes no abandoned result.
    // Result-only discards release immediately and cannot reach a subsequently admitted PTT slot.
    bool VoiceInput::discardAutomatic(const TranscriptionRequest& expected) {
        if (expected.mode != VoiceInputMode::AUTO) { return false; }
        std::lock_guard lock(mutex);
        if (job && sameOwner(expected, *job)) {
            cancelled = true;
            discardJob = true;
            status = "cancelling";
        } else if (result && sameOwner(expected, result->request)) {
            result.reset();
            status = blocked ? "error" : "idle";
            reason = blocked ? "device_cleanup_failed" : std::string();
        } else { return false; }
        cv.notify_all();
        return true;
    }

    // Only a deliberate valid session arm starts heartbeat checks without an active capture.
    void VoiceInput::watchAutomatic(bool armed) {
        automaticWatch = armed;
        cv.notify_all();
    }

    // Reading a budget never creates work, clears a counter or contacts the server.
    bool VoiceInput::automaticQuotaExhausted(std::uint64_t arm) const {
        const auto now = clock.now();
        std::lock_guard lock(mutex);
        if (arm < uploadArm || (arm == uploadArm && armUploads >= 3)) { return true; }
        unsigned recent = 0;
        for (const auto time : automaticUploads) { if (now < time || now - time < std::chrono::seconds(60)) { ++recent; } }
        return recent >= 3;
    }

    // Matching admission and release under one lock prevents a stale key-up reaching a replacement slot.
    bool VoiceInput::releaseOwner(const TranscriptionRequest& expected) {
        std::lock_guard lock(mutex);
        if (!job || !sameOwner(expected, *job)) { return false; }
        release();
        return true;
    }

    // PTT keeps its deliberate behavior; AUTO needs the same proven quiet output revision.
    bool VoiceInput::outputCurrent(const TranscriptionRequest& request) const noexcept {
        if (request.mode == VoiceInputMode::PTT) { return true; }
        return request.mode == VoiceInputMode::AUTO && output && output->stillQuiet(request.outputRevision);
    }

    // No sensitive payloads are projected into render snapshots.
    VoiceInputView VoiceInput::view() const {
        std::lock_guard lock(mutex);
        const bool automatic = job ? job->mode == VoiceInputMode::AUTO : result && result->request.mode == VoiceInputMode::AUTO;
        return {bool(job || result), status, reason, automatic};
    }

    // The result becomes unavailable before the panel makes any submission decision.
    std::optional<VoiceInputResult> VoiceInput::takeResult() {
        std::lock_guard lock(mutex);
        if (result && (!outputCurrent(result->request) || (result->request.mode == VoiceInputMode::AUTO
            && clock.now() >= result->request.automatic.deadline))) {
            result->text.clear();
            result->reason = "cancelled";
        }
        auto value = std::move(result);
        result.reset();
        return value;
    }

    // Callbacks and I/O never run while a state mutation holds this mutex.
    void VoiceInput::state(const char* value) {
        std::lock_guard lock(mutex);
        if (!cancelled) {
            status = value;
        }
    }

    // Wait spacing remains interruptible by cancel/stop, including between status polls.
    bool VoiceInput::wait(std::chrono::milliseconds duration) {
        std::unique_lock lock(mutex);
        return cv.wait_for(lock, duration, [this]() { return stopping || cancelled; });
    }

    // The rolling list never grows beyond3 attempts; monotonic clock rollback cannot erase a budget.
    // New arms reset only their own counter, never the shared rolling-minute or five-second spacing.
    bool VoiceInput::reserveAutomaticUpload(const TranscriptionRequest& request) {
        const auto now = clock.now();
        std::lock_guard lock(mutex);
        if (!request.automatic.valid() || now >= request.automatic.deadline || request.automatic.arm < uploadArm) { return false; }
        while (!automaticUploads.empty() && now >= automaticUploads.front() && now - automaticUploads.front() >= std::chrono::seconds(60)) {
            automaticUploads.pop_front();
        }
        if (automaticUploads.size() >= 3 || (!automaticUploads.empty()
            && (now < automaticUploads.back() || now - automaticUploads.back() < std::chrono::seconds(5)))) { return false; }
        if (request.automatic.arm != uploadArm) { uploadArm = request.automatic.arm; armUploads = 0; }
        if (armUploads >= 3) { return false; }
        automaticUploads.push_back(now);
        ++armUploads;
        return true;
    }

    // Release starts one job lifetime; uncertain upload/status/exception always cancels best-effort and never retries.
    VoiceInputResult VoiceInput::process(TranscriptionRequest request) {
        VoiceInputResult completed{request, {}, "cancelled"};
        bool issued = false;
        try {
            if (cancelled || stopping || !outputCurrent(request)) {
                return completed;
            }
            if (!transport.ready()) {
                completed.reason = "not_ready";
                return completed;
            }
            if (cancelled || stopping || released || !outputCurrent(request)) {
                completed.reason = released && !cancelled ? "short_capture" : "cancelled";
                return completed;
            }
            auto audio = request.mode == VoiceInputMode::AUTO
                ? capture.recordAutomatic(request.automatic, cancelled, [this](bool recording) { state(recording ? "recording" : "listening"); })
                : capture.record(released, cancelled, releaseNs, [this]() { state("recording"); });
            if (audio.cleanupBlocked) {
                std::lock_guard lock(mutex);
                blocked = true;
            }
            if (cancelled || stopping || !outputCurrent(request) || !audio.reason.empty() || audio.cleanupBlocked) {
                completed.reason = cancelled || stopping || !outputCurrent(request) ? "cancelled" : audio.reason;
                if (audio.cleanupBlocked) {
                    completed.reason = "device_cleanup_failed";
                }
                return completed;
            }
            const bool finalized = request.mode == VoiceInputMode::AUTO ? audio.automaticComplete : released.load();
            const auto maximum = request.mode == VoiceInputMode::AUTO ? AutomaticSegment::MAX_PCM : MAX_PCM;
            const auto minimum = request.mode == VoiceInputMode::AUTO ? std::size_t(16000) : MIN_PCM;
            const bool oversized = request.mode == VoiceInputMode::AUTO ? audio.pcm.size() >= maximum : audio.pcm.size() > maximum;
            if (!finalized || audio.pcm.size() < minimum || oversized || audio.pcm.size() % 2 != 0) {
                completed.reason = "short_capture";
                return completed;
            }
            if (std::all_of(audio.pcm.begin(), audio.pcm.end(), [](std::uint8_t value) { return value == 0; })) {
                completed.reason = "silent_capture";
                return completed;
            }
            if (request.mode == VoiceInputMode::AUTO && !reserveAutomaticUpload(request)) {
                completed.reason = "upload_limit";
                return completed;
            }
            state("transcribing");
            request.issuedAtMs = clock.unixMs();
            completed.request = request;
            issued = true;
            auto deadline = clock.now() + std::chrono::seconds(45);
            if (request.mode == VoiceInputMode::AUTO) { deadline = (std::min)(deadline, request.automatic.deadline); }
            if (cancelled || stopping || !outputCurrent(request)) {
                transport.cancel(request);
                return completed;
            }
            auto answer = transport.submit(request, audio.pcm);
            audio.pcm.clear();
            while (!cancelled && !stopping && outputCurrent(request) && clock.now() < deadline) {
                if (answer.state == "ready") {
                    if (validTranscript(answer.text)) {
                        completed.text = std::move(answer.text);
                        completed.reason.clear();
                        return completed;
                    }
                    break;
                }
                if (answer.state != "queued" && answer.state != "running") {
                    break;
                }
                if (wait(POLL_INTERVAL)) {
                    break;
                }
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - clock.now());
                if (left.count() <= 0) {
                    break;
                }
                answer = transport.poll(request, left);
            }
            completed.reason = cancelled || stopping ? "cancelled" : "transcription_failed";
            transport.cancel(request);
        } catch (...) {
            completed.text.clear();
            completed.reason = "voice_failed";
            if (issued) {
                try {
                    transport.cancel(request);
                } catch (...) {
                    // Unknown cancellation is bounded by the server job TTL; never retry or reveal raw diagnostics.
                }
            }
        }
        return completed;
    }

    // A completed result keeps the slot busy until native consumes it, preventing duplicate/replayed delivery.
    // Device cleanup has already returned before this slot can publish a result.
    void VoiceInput::run() {
        for (;;) {
            TranscriptionRequest request;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [this]() { return stopping || job.has_value(); });
                if (stopping) {
                    return;
                }
                request = *job;
            }
            auto completed = process(request);
            bool abandoned = false;
            {
                std::lock_guard lock(mutex);
                if (cancelled || stopping || !outputCurrent(request)
                    || (request.mode == VoiceInputMode::AUTO && clock.now() >= request.automatic.deadline)) {
                    completed.text.clear();
                    completed.reason = "cancelled";
                }
                job.reset();
                abandoned = discardJob;
                // Discarded text does not erase sticky driver quarantine from the visible state.
                status = abandoned || completed.reason.empty() ? "idle" : "error";
                reason = abandoned ? std::string() : completed.reason;
                if (blocked) {
                    status = "error";
                    reason = "device_cleanup_failed";
                }
                if (!abandoned) { result = std::move(completed); }
                discardJob = false;
                cv.notify_all();
            }
            // A pending held PTT intent can proceed once, even when disarm stopped the armed heartbeat.
            if (abandoned && pulse) { try { pulse(); } catch (...) { /* Deferred game recovery remains available. */ } }
        }
    }

    // Idle means no scheduled game polling; active HTTP/capture gets a bounded queue attempt every50ms.
    void VoiceInput::watch() {
        for (;;) {
            std::optional<TranscriptionRequest> watched;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [this]() { return stopping || job || result || automaticWatch.load(); });
                if (stopping) {
                    return;
                }
                if (job) { watched = *job; }
                else if (result) { watched = result->request; }
            }
            if (watched && (!outputCurrent(*watched) || (watched->mode == VoiceInputMode::AUTO && clock.now() >= watched->automatic.deadline))) {
                cancelOwner(*watched);
            }
            bool queued = false;
            try {
                // OS foreground checks must still run when the game has paused its task queue after alt-tab.
                queued = foreground && foreground() && pulse && pulse();
            } catch (...) {
                // Missing game-task delivery cannot authorize voice publication.
            }
            if (!queued) {
                automaticWatch = false;
                if (watched) { cancelOwner(*watched); }
            }
            std::unique_lock lock(mutex);
            cv.wait_for(lock, std::chrono::milliseconds(50), [this]() { return stopping.load(); });
        }
    }
}
