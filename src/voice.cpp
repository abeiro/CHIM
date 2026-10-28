// Implements voiced-reply support: speech ID and WAV validation, a portable SHA-256,
// the playback step decision, VoiceTicket and the VoicePlayer worker that downloads,
// verifies, caches, plays and reports each speech.

#include "voice.h"

#include "json_http.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <fstream>
#include <system_error>
#include <utility>

namespace chim {
    namespace {
        using json = nlohmann::json;

        constexpr auto        DELIVERY_PATH = "/api/v1/dialogue/speechdelivery";
        constexpr std::size_t MAX_QUEUED_VOICES = 2;
        constexpr std::size_t SEEN_SPEECH_IDS = 256;
        constexpr std::size_t MAX_UNREMOVED = 16;
        constexpr std::size_t MAX_SWEEP_ENTRIES = 256;
        constexpr int         MAX_DELIVERY_POSTS = 3;
        constexpr auto        DELIVERY_BACKOFF = std::chrono::milliseconds(250);
        constexpr auto        MIN_POST_ATTEMPT = std::chrono::milliseconds(200);
        constexpr auto        HTTP_MAX_TIMEOUT = std::chrono::milliseconds(3000);
        constexpr auto        DELIVERY_BUDGET = std::chrono::milliseconds(7000);
        constexpr auto        SHUTDOWN_BUDGET = std::chrono::milliseconds(1500);
        // The whole download, also bounded by the turn deadline.
        constexpr auto        DOWNLOAD_BUDGET = std::chrono::milliseconds(30000);
        // State checks of the active voice; none while idle.
        constexpr auto        VOICE_POLL_INTERVAL = std::chrono::milliseconds(50);
        // After a cancellation, the game thread gets this long to stop and settle
        // the voice; then the worker settles it as not_spoken and the next
        // game-thread check stops the handle.
        constexpr auto        CANCEL_GRACE = std::chrono::milliseconds(2000);
        // Without any game-thread progress, the worker gives up this long after
        // the turn deadline.
        constexpr auto        DEADLINE_GRACE = std::chrono::milliseconds(1000);

        // True when every character is a lowercase hex digit.
        bool lowerHex(std::string_view argText) {
            return std::all_of(argText.begin(), argText.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        }

        // Reads a little-endian 32-bit value at argAt; the caller has checked the bounds.
        std::uint32_t le32(std::string_view argBytes, std::size_t argAt) {
            return static_cast<std::uint32_t>(static_cast<unsigned char>(argBytes[argAt])) |
                (static_cast<std::uint32_t>(static_cast<unsigned char>(argBytes[argAt + 1])) << 8) |
                (static_cast<std::uint32_t>(static_cast<unsigned char>(argBytes[argAt + 2])) << 16) |
                (static_cast<std::uint32_t>(static_cast<unsigned char>(argBytes[argAt + 3])) << 24);
        }

        // Reads a little-endian 16-bit value at argAt; the caller has checked the bounds.
        std::uint16_t le16(std::string_view argBytes, std::size_t argAt) {
            return static_cast<std::uint16_t>(static_cast<unsigned char>(argBytes[argAt]) |
                                            (static_cast<unsigned char>(argBytes[argAt + 1]) << 8));
        }

        // Gateway statuses (502/503/504): the same report may be posted again.
        bool transientStatus(int argStatus) {
            return argStatus == 502 || argStatus == 503 || argStatus == 504;
        }

        // The time left before argDeadline, capped at argMax and never below 1 ms.
        std::chrono::milliseconds boundedTimeout(std::chrono::steady_clock::time_point argDeadline, std::chrono::milliseconds argMax) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(argDeadline - std::chrono::steady_clock::now());
            // A zero max timeout would mean unbounded in cpp-httplib, so at least 1 ms.
            return (std::max)(std::chrono::milliseconds(1), (std::min)(argMax, left));
        }

        // True only for exact speech cache names (speech_<32 hex>.wav or .wav.tmp), so cleanup never deletes other files.
        bool speechFileName(const std::string& argName) {
            constexpr std::string_view wav = ".wav";
            constexpr std::string_view tmp = ".wav.tmp";
            std::string_view           name = argName;
            if (name.size() > tmp.size() && name.substr(name.size() - tmp.size()) == tmp) {
                name.remove_suffix(tmp.size());
            } else if (name.size() > wav.size() && name.substr(name.size() - wav.size()) == wav) {
                name.remove_suffix(wav.size());
            } else {
                return false;
            }
            return validSpeechId(name);
        }

        // ----- SHA-256 (FIPS 180-4) -----

        constexpr std::array<std::uint32_t, 64> SHA256_K = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
            0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
            0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
            0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
            0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
        };

        // Rotates a 32-bit word right, as SHA-256 requires.
        std::uint32_t rotr(std::uint32_t argValue, int argBits) {
            return (argValue >> argBits) | (argValue << (32 - argBits));
        }

        // Applies the SHA-256 compression function to one 64-byte block (FIPS 180-4).
        // It expands the message schedule to 64 words, then advances argState by 64 rounds.
        void sha256Block(std::array<std::uint32_t, 8>& argState, const unsigned char* argBlock) {
            std::array<std::uint32_t, 64> w{};
            for (int i = 0; i < 16; ++i) {
                w[i] = (static_cast<std::uint32_t>(argBlock[i * 4]) << 24) | (static_cast<std::uint32_t>(argBlock[i * 4 + 1]) << 16) |
                    (static_cast<std::uint32_t>(argBlock[i * 4 + 2]) << 8) | static_cast<std::uint32_t>(argBlock[i * 4 + 3]);
            }
            for (int i = 16; i < 64; ++i) {
                const auto s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
                const auto s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
                w[i] = w[i - 16] + s0 + w[i - 7] + s1;
            }
            auto a = argState[0], b = argState[1], c = argState[2], d = argState[3];
            auto e = argState[4], f = argState[5], g = argState[6], h = argState[7];
            for (int i = 0; i < 64; ++i) {
                const auto s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
                const auto ch = (e & f) ^ (~e & g);
                const auto t1 = h + s1 + ch + SHA256_K[i] + w[i];
                const auto s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
                const auto maj = (a & b) ^ (a & c) ^ (b & c);
                const auto t2 = s0 + maj;
                h = g;
                g = f;
                f = e;
                e = d + t1;
                d = c;
                c = b;
                b = a;
                a = t1 + t2;
            }
            argState[0] += a;
            argState[1] += b;
            argState[2] += c;
            argState[3] += d;
            argState[4] += e;
            argState[5] += f;
            argState[6] += g;
            argState[7] += h;
        }

        // The delivery acknowledgement must echo this speech, turn, status and
        // reason (null for spoken); duplicate must be a boolean.
        bool acknowledgesDelivery(const json& argAck, const VoiceTicket& argTicket) {
            if (!argAck.is_object()) {
                return false;
            }
            const auto accepted = argAck.find("accepted");
            const auto duplicate = argAck.find("duplicate");
            const auto speech = argAck.find("speech");
            if (accepted == argAck.end() || *accepted != true || duplicate == argAck.end() || !duplicate->is_boolean() || speech == argAck.end() ||
                !speech->is_object()) {
                return false;
            }
            const auto& job = argTicket.job();
            const auto  speechId = speech->find("speech_id");
            const auto  turnId = speech->find("turn_id");
            const auto  status = speech->find("status");
            const auto  reason = speech->find("reason");
            const auto  at = speech->find("at");
            const json  expectedReason = argTicket.spoken() ? json(nullptr) : json(argTicket.reason());
            return speechId != speech->end() && *speechId == job.speech.speechId && turnId != speech->end() && *turnId == job.fences.turnId &&
                status != speech->end() && *status == (argTicket.spoken() ? "spoken" : "not_spoken") && reason != speech->end() &&
                *reason == expectedReason && at != speech->end() && at->is_string();
        }
    }

    // "speech_" followed by exactly 32 lowercase hex characters.
    bool validSpeechId(std::string_view argId) {
        constexpr std::string_view prefix = "speech_";
        return argId.size() == prefix.size() + 32 && argId.substr(0, prefix.size()) == prefix && lowerHex(argId.substr(prefix.size()));
    }

    // Builds the only audio route ever fetched for a speech ID.
    std::string speechAudioPath(std::string_view argSpeechId) {
        return "/api/v1/dialogue/speeches/" + std::string(argSpeechId) + "/audio";
    }

    // True for the reasons the server accepts in a not_spoken delivery report.
    bool validDeliveryReason(std::string_view argReason) {
        return argReason == "cancelled" || argReason == "context_changed" || argReason == "target_unavailable" || argReason == "download_failed" ||
            argReason == "invalid_audio" || argReason == "playback_failed" || argReason == "shutdown";
    }

    // Validates reply.speech: the speech ID, the exact audio route for it, a 64-character
    // lowercase SHA-256, audio/wav and a size within the WAV limits. argOut is filled only
    // when every check passes.
    bool readSpeechMeta(const json& argSpeech, SpeechMeta& argOut, bool argOrderedSegments) {
        if (!argSpeech.is_object()) {
            return false;
        }
        const auto content = argSpeech.find("content");
        // Mixed audio is accepted only by the explicitly role-aware whole-WAV path.
        if (argOrderedSegments ? (content == argSpeech.end() || !content->is_string() || *content != "ordered_segments")
            : (content != argSpeech.end() && (!content->is_string() || *content != "dialogue"))) {
            return false;
        }
        const auto id = argSpeech.find("speech_id");
        const auto path = argSpeech.find("audio_path");
        const auto sha = argSpeech.find("audio_sha256");
        const auto bytes = argSpeech.find("audio_bytes");
        const auto type = argSpeech.find("content_type");
        if (id == argSpeech.end() || !id->is_string() || path == argSpeech.end() || !path->is_string() || sha == argSpeech.end() || !sha->is_string() ||
            bytes == argSpeech.end() || !bytes->is_number_integer() || type == argSpeech.end() || !type->is_string()) {
            return false;
        }
        const auto& speechId = id->get_ref<const std::string&>();
        const auto& digest = sha->get_ref<const std::string&>();
        if (!validSpeechId(speechId) || path->get_ref<const std::string&>() != speechAudioPath(speechId) || digest.size() != 64 ||
            !lowerHex(digest) || type->get_ref<const std::string&>() != "audio/wav") {
            return false;
        }
        std::uint64_t size = 0;
        if (bytes->is_number_unsigned()) {
            size = bytes->get<std::uint64_t>();
        } else {
            const auto value = bytes->get<std::int64_t>();
            if (value < 0) {
                return false;
            }
            size = static_cast<std::uint64_t>(value);
        }
        // 44 bytes is the smallest RIFF/WAVE with a fmt and a data chunk.
        if (size < 46 || size > MAX_SPEECH_BYTES) {
            return false;
        }
        argOut.speechId = speechId;
        argOut.sha256 = digest;
        argOut.bytes = size;
        return true;
    }

    // Walks the RIFF chunks with every offset bounds-checked and accepts only the format
    // described in voice.h: one PCM16 mono fmt chunk before one data chunk of whole frames.
    // The duration comes from the exact frame count, rounded up to whole milliseconds.
    bool parseWav(std::string_view argBytes, WavInfo& argInfo) {
        if (argBytes.size() < 12 || argBytes.size() > MAX_SPEECH_BYTES || argBytes.substr(0, 4) != "RIFF" || argBytes.substr(8, 4) != "WAVE" ||
            static_cast<std::uint64_t>(le32(argBytes, 4)) + 8 != argBytes.size()) {
            return false;
        }
        bool         haveFormat = false;
        bool         haveData = false;
        WavInfo      info;
        std::uint16_t blockAlign = 0;
        std::size_t  at = 12;
        while (at < argBytes.size()) {
            if (argBytes.size() - at < 8) {
                return false;
            }
            const auto id = argBytes.substr(at, 4);
            const auto size = static_cast<std::uint64_t>(le32(argBytes, at + 4));
            const auto body = at + 8;
            if (size > argBytes.size() - body) {
                return false;
            }
            if (id == "fmt ") {
                if (haveFormat || haveData || size < 16) {
                    return false;
                }
                const auto format = le16(argBytes, body);
                info.channels = le16(argBytes, body + 2);
                info.sampleRate = le32(argBytes, body + 4);
                const auto byteRate = le32(argBytes, body + 8);
                blockAlign = le16(argBytes, body + 12);
                const auto bits = le16(argBytes, body + 14);
                if (format != 1 || bits != 16 || info.channels != 1 || info.sampleRate < MIN_SPEECH_SAMPLE_RATE ||
                    info.sampleRate > MAX_SPEECH_SAMPLE_RATE || blockAlign != info.channels * 2 ||
                    static_cast<std::uint64_t>(byteRate) != static_cast<std::uint64_t>(info.sampleRate) * blockAlign) {
                    return false;
                }
                haveFormat = true;
            } else if (id == "data") {
                if (!haveFormat || haveData || size == 0 || size % blockAlign != 0) {
                    return false;
                }
                info.dataBytes = static_cast<std::uint32_t>(size);
                haveData = true;
            }
            // Chunks are word-aligned; a pad byte must still be inside the file.
            const auto next = body + size + (size & 1);
            if (next > argBytes.size()) {
                return false;
            }
            at = static_cast<std::size_t>(next);
        }
        if (!haveFormat || !haveData) {
            return false;
        }
        // Exact: frames / rate <= 120 s, without a rounded millisecond value.
        const auto frames = static_cast<std::uint64_t>(info.dataBytes / blockAlign);
        if (frames > static_cast<std::uint64_t>(MAX_SPEECH_SECONDS) * info.sampleRate) {
            return false;
        }
        info.durationMs = static_cast<std::uint32_t>((frames * 1000 + info.sampleRate - 1) / info.sampleRate);
        argInfo = info;
        return true;
    }

    // Hashes the whole buffer: full 64-byte blocks first, then one or two padded tail blocks
    // holding the 0x80 marker and the bit length. Returns 64 lowercase hex characters, the
    // format of reply.speech.audio_sha256.
    std::string sha256Hex(std::string_view argBytes) {
        std::array<std::uint32_t, 8> state = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
        const auto*                  data = reinterpret_cast<const unsigned char*>(argBytes.data());
        const std::size_t            whole = argBytes.size() / 64;
        for (std::size_t i = 0; i < whole; ++i) {
            sha256Block(state, data + i * 64);
        }
        std::array<unsigned char, 128> tail{};
        const std::size_t              rest = argBytes.size() - whole * 64;
        if (rest > 0) {
            std::memcpy(tail.data(), data + whole * 64, rest);
        }
        tail[rest] = 0x80;
        const std::size_t tailBlocks = rest + 1 + 8 <= 64 ? 1 : 2;
        const auto        bits = static_cast<std::uint64_t>(argBytes.size()) * 8;
        for (int i = 0; i < 8; ++i) {
            tail[tailBlocks * 64 - 1 - i] = static_cast<unsigned char>(bits >> (8 * i));
        }
        for (std::size_t i = 0; i < tailBlocks; ++i) {
            sha256Block(state, tail.data() + i * 64);
        }
        static constexpr char digits[] = "0123456789abcdef";
        std::string           out;
        out.reserve(64);
        for (const auto word : state) {
            for (int shift = 28; shift >= 0; shift -= 4) {
                out += digits[(word >> shift) & 0xF];
            }
        }
        return out;
    }

    // Decides one playback step from the latest game-thread observation (rules in voice.h).
    // It never infers a stop from time alone: a stop counts as spoken only when the proven
    // playback covers the file's duration.
    VoiceStep classifyVoice(const VoiceObservation& argObservation, bool& argNowObserved, std::string& argReason) {
        argNowObserved = false;
        const auto& o = argObservation;
        if (o.pastDeadline) {
            argReason = "playback_failed";
            return VoiceStep::NOT_SPOKEN;
        }
        if (!o.observedBefore) {
            if (o.valid && o.playing) {
                argNowObserved = true;
                return VoiceStep::CONTINUE;
            }
            if (!o.valid || o.sinceStart >= o.startupLimit) {
                argReason = "playback_failed";
                return VoiceStep::NOT_SPOKEN;
            }
            return VoiceStep::CONTINUE;
        }
        if (o.valid && o.playing) {
            return VoiceStep::CONTINUE;
        }
        // Playing was observed and has ended, either stopped or with a handle the
        // engine may invalidate on completion. Neither tells a natural end from
        // an external early stop, so the proven playback must cover the file:
        // a stop earlier than the duration minus the tolerance is not_spoken.
        const auto tolerance = (std::min)(VOICE_COMPLETION_TOLERANCE, o.duration / 2);
        if (o.duration > std::chrono::milliseconds(0) && o.playedFor + tolerance >= o.duration) {
            return VoiceStep::SPOKEN;
        }
        argReason = "playback_failed";
        return VoiceStep::NOT_SPOKEN;
    }

    // ----- VoiceTicket -----

    // Stores the job and its cache resource path; the ticket starts unclaimed and unsettled.
    VoiceTicket::VoiceTicket(VoiceJob argJob, std::string argResourcePath, std::uint64_t argSequence, std::optional<bool> argSequenceResult,
        std::shared_ptr<VoiceOutputHold> argOutputHold, std::shared_ptr<VoiceTicket> argSequenceLine) :
        memberJob(std::move(argJob)),
        memberResourcePath(std::move(argResourcePath)),
        memberSequence(argSequence),
        memberSequenceResult(argSequenceResult), memberOutputHold(std::move(argOutputHold)), memberSequenceLine(std::move(argSequenceLine)) {}

    // Records the first cancellation reason (an unknown reason becomes "cancelled") and wakes
    // waiters; ignored once the ticket is settled or already cancelled.
    void VoiceTicket::cancel(std::string_view argReason) {
        {
            std::lock_guard lock(memberMutex);
            if (memberEnded || !memberCancelReason.empty()) {
                return;
            }
            memberCancelReason = validDeliveryReason(argReason) ? std::string(argReason) : std::string("cancelled");
        }
        memberCv.notify_all();
    }

    // The first cancellation reason, or empty when not cancelled.
    std::string VoiceTicket::cancelReason() const {
        std::lock_guard lock(memberMutex);
        return memberCancelReason;
    }

    // Game thread: claims the right to start playback once; false after a cancellation, a settle or an earlier claim.
    bool VoiceTicket::claimStart() {
        std::lock_guard lock(memberMutex);
        if (memberSequenceResult.has_value() || memberEnded || memberClaimed || !memberCancelReason.empty()) {
            return false;
        }
        memberClaimed = true;
        return true;
    }

    // Game thread: records that the engine reported the sound playing.
    void VoiceTicket::markPlaying() {
        std::lock_guard lock(memberMutex);
        memberObserved = true;
    }

    // True once playback has been observed.
    bool VoiceTicket::playingObserved() const {
        std::lock_guard lock(memberMutex);
        return memberObserved;
    }

    // Records the validated file's duration for the completion check.
    void VoiceTicket::setDuration(std::chrono::milliseconds argDuration) {
        std::lock_guard lock(memberMutex);
        memberDuration = argDuration;
    }

    // The validated file's duration, or zero before it is known.
    std::chrono::milliseconds VoiceTicket::duration() const {
        std::lock_guard lock(memberMutex);
        return memberDuration;
    }

    // Voice worker: stores the verified bytes; the caller checked them and the job's eligibility.
    void VoiceTicket::keepFacialAudio(std::string argAudio) {
        std::lock_guard lock(memberMutex);
        memberFacialAudio = std::move(argAudio);
    }

    // Takes the kept bytes once; the ticket keeps none afterwards.
    std::string VoiceTicket::takeFacialAudio() {
        std::lock_guard lock(memberMutex);
        return std::exchange(memberFacialAudio, std::string());
    }

    // Settles the ticket once. Spoken is accepted only when nobody cancelled and playback was
    // observed; otherwise the cancellation reason, a valid argReason or playback_failed is kept.
    bool VoiceTicket::finish(bool argSpoken, std::string argReason) {
        {
            std::lock_guard lock(memberMutex);
            if (memberEnded) {
                return false;
            }
            memberEnded = true;
            if (argSpoken && memberCancelReason.empty() && memberObserved) {
                memberSpoken = true;
                memberReason.clear();
            } else {
                memberSpoken = false;
                if (!memberCancelReason.empty()) {
                    memberReason = memberCancelReason;
                } else if (validDeliveryReason(argReason)) {
                    memberReason = std::move(argReason);
                } else {
                    memberReason = "playback_failed";
                }
            }
        }
        memberCv.notify_all();
        return true;
    }

    // True once the ticket is settled.
    bool VoiceTicket::ended() const {
        std::lock_guard lock(memberMutex);
        return memberEnded;
    }

    // The settled result: true only for a confirmed spoken outcome.
    bool VoiceTicket::spoken() const {
        std::lock_guard lock(memberMutex);
        return memberSpoken;
    }

    // The settled not_spoken reason, or empty when spoken.
    std::string VoiceTicket::reason() const {
        std::lock_guard lock(memberMutex);
        return memberReason;
    }

    // Waits up to argWait for the ticket to settle; true once it has.
    bool VoiceTicket::waitEnded(std::chrono::milliseconds argWait) {
        std::unique_lock lock(memberMutex);
        return memberCv.wait_for(lock, argWait, [this]() { return memberEnded; });
    }

    // ----- VoicePlayer -----

    // Stores the settings; start() launches the worker.
    VoicePlayer::VoicePlayer(std::string argApiBase, Log& argLog, VoiceEngine& argEngine, std::filesystem::path argCacheDir, std::string argResourcePrefix) :
        memberApiBase(std::move(argApiBase)),
        memberLog(argLog),
        memberEngine(argEngine),
        memberCacheDir(std::move(argCacheDir)),
        memberResourcePrefix(std::move(argResourcePrefix)) {}

    // Stops and joins the worker before the engine and log it uses go away.
    VoicePlayer::~VoicePlayer() {
        stop();
    }

    // Starts the worker once. A thread creation failure is logged and returns false; dispatch()
    // then settles each job as not_spoken (playback_failed) instead of queueing it.
    bool VoicePlayer::start() {
        if (memberWorker.joinable()) {
            return true;
        }
        memberStopping = false;
        try {
            // The thread entry catches any exception escaping run(); recovery can still
            // terminate in MSVC Debug builds (see abandonAfterAbort). An
            // aborted worker closes dispatch and settles the voices it still owned,
            // so dispatch() settles later jobs at once instead of queueing them for a
            // worker that no longer runs.
            memberWorker = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    memberStopping = true;
                    memberLog.writeFailure("voice_worker_aborted", {}, {}, std::current_exception());
                    abandonAfterAbort();
                }
            });
        } catch (const std::system_error& e) {
            memberLog.write("voice_worker_start_failed", "code=" + std::to_string(e.code().value()));
            return false;
        }
        return true;
    }

    // Cancels the active and queued voices with "shutdown", wakes the worker and joins it.
    // The worker settles and reports them with the short shutdown budget before it exits.
    void VoicePlayer::stop() {
        if (!memberWorker.joinable()) {
            return;
        }
        {
            std::lock_guard lock(memberMutex);
            memberStopping = true;
            if (memberActive) {
                memberActive->cancel("shutdown");
            }
            for (const auto& ticket : memberQueue) {
                ticket->cancel("shutdown");
            }
        }
        memberCv.notify_all();
        memberWorker.join();
        memberLog.write("voice_worker_stopped");
    }

    // True when this speech ID was already accepted.
    bool VoicePlayer::seen(const std::string& argSpeechId) {
        std::lock_guard lock(memberMutex);
        return std::find(memberSeen.begin(), memberSeen.end(), argSpeechId) != memberSeen.end();
    }

    // The cache path of a speech ID inside the cache folder.
    std::filesystem::path VoicePlayer::cacheFile(const std::string& argSpeechId) const {
        return memberCacheDir / (argSpeechId + ".wav");
    }

    // Accepts a speech ID at most once per process and creates its numbered ticket. The caller holds memberMutex.
    bool VoicePlayer::acceptLocked(VoiceJob& argJob, std::shared_ptr<VoiceTicket>& argTicket) {
        const auto id = argJob.speech.speechId;
        if (std::find(memberSeen.begin(), memberSeen.end(), id) != memberSeen.end()) {
            // Never played or reported twice: the first acceptance owns it.
            memberLog.write("voice_duplicate_ignored", "speech_id=" + id);
            return false;
        }
        // Numbered under the lock, so queue order and sequence order agree.
        auto resourcePath = memberResourcePrefix + id + ".wav";
        argTicket = std::make_shared<VoiceTicket>(std::move(argJob), std::move(resourcePath), ++memberSequence, std::nullopt, memberOutputGate.acquire());
        memberSeen.push_back(id);
        if (memberSeen.size() > SEEN_SPEECH_IDS) {
            memberSeen.pop_front();
        }
        return true;
    }

    // Queues an accepted job for the worker. When the queue is full or the worker is not
    // running, the job is settled as not_spoken, reported on the calling thread and the
    // engine is told it ended.
    std::shared_ptr<VoiceTicket> VoicePlayer::dispatch(VoiceJob argJob) {
        std::shared_ptr<VoiceTicket> ticket;
        bool                         queued = false;
        {
            std::lock_guard lock(memberMutex);
            if (!acceptLocked(argJob, ticket)) {
                return {};
            }
            if (!memberStopping && memberWorker.joinable() && memberQueue.size() < MAX_QUEUED_VOICES) {
                memberQueue.push_back(ticket);
                queued = true;
            }
        }
        if (queued) {
            memberCv.notify_all();
            return ticket;
        }
        memberLog.write("voice_queue_full", "speech_id=" + ticket->job().speech.speechId + " turn_id=" + ticket->job().fences.turnId);
        ticket->finish(false, memberStopping ? "shutdown" : "playback_failed");
        report(ticket, memberStopping ? SHUTDOWN_BUDGET : DELIVERY_BUDGET);
        memberEngine.ended(ticket);
        return ticket;
    }

    // Ends the turn separately from its individual speech tickets; no download or receipt. The ending
    // only retains the current line ticket, so the game thread can settle that exact line before it reports.
    void VoicePlayer::endSequence(const VoiceJob& argLast, bool argSpoken, const std::string& argReason, std::shared_ptr<VoiceTicket> argLine,
        std::shared_ptr<VoiceOutputHold> argOutputHold) {
        auto job = argLast;
        job.progressive = false;
        auto ending = std::make_shared<VoiceTicket>(std::move(job), std::string(), 0, argSpoken, std::move(argOutputHold), std::move(argLine));
        ending->finish(false, argReason); // no synthetic claim that another audio file played
        memberEngine.ended(ending);
    }

    // Settles a voiced reply that was never presented as not_spoken with argReason and reports it; nothing is downloaded or played.
    void VoicePlayer::refuse(VoiceJob argJob, std::string_view argReason) {
        std::shared_ptr<VoiceTicket> ticket;
        {
            std::lock_guard lock(memberMutex);
            if (!acceptLocked(argJob, ticket)) {
                return;
            }
        }
        // Never claimed, queued or started: there is no handle or voice turn
        // to release, so the engine is not called.
        ticket->finish(false, std::string(argReason));
        memberLog.write("voice_refused", "speech_id=" + ticket->job().speech.speechId + " turn_id=" + ticket->job().fences.turnId + " reason=" + ticket->reason());
        report(ticket, memberStopping ? SHUTDOWN_BUDGET : DELIVERY_BUDGET);
    }

    // Cancels the active or queued voice of this turn with argReason and wakes the worker.
    void VoicePlayer::cancelTurn(const std::string& argTurnId, std::string_view argReason) {
        {
            std::lock_guard lock(memberMutex);
            if (memberActive && memberActive->job().fences.turnId == argTurnId) {
                memberActive->cancel(argReason);
            }
            for (const auto& ticket : memberQueue) {
                if (ticket->job().fences.turnId == argTurnId) {
                    ticket->cancel(argReason);
                }
            }
        }
        memberCv.notify_all();
    }

    // Worker loop: sweeps old cache files once, then processes one queued voice at a time
    // until it is stopped with an empty queue. Any exception from process(), standard or
    // not, is logged and settles the voice as playback_failed; cancel, finish and poll
    // share one guard (voice_cleanup_error), and poll runs last, so a throw there skips
    // nothing. Every voice is then reported once, its cache file removed when process()
    // returned normally, and the engine told once that it ended. The report, cache removal
    // and ended() each have their own guard, so a later failure never repeats an earlier
    // step, and the active-slot release still runs.
    void VoicePlayer::run() {
        try {
            sweepCache();
        } catch (...) {
            memberLog.writeFailure("voice_cache_error", {}, {}, std::current_exception());
        }
        while (true) {
            std::shared_ptr<VoiceTicket> ticket;
            {
                std::unique_lock lock(memberMutex);
                memberCv.wait(lock, [this]() { return memberStopping.load() || !memberQueue.empty(); });
                if (memberQueue.empty()) {
                    return;
                }
                ticket = memberQueue.front();
                memberQueue.pop_front();
                memberActive = ticket;
                memberActiveEnded = false;
            }
            std::exception_ptr error;
            try {
                process(ticket);
            } catch (...) {
                error = std::current_exception();
            }
            try {
                // Audio kept for a start task that never ran is not held while reporting.
                ticket->takeFacialAudio();
            } catch (...) {
                // Not taken: the bytes are released with the ticket instead.
            }
            const auto& speechId = ticket->job().speech.speechId;
            if (error) {
                memberLog.writeFailure("voice_worker_error", "speech_id=", speechId, error);
                try {
                    ticket->cancel("playback_failed");
                    ticket->finish(false, "playback_failed");
                    memberEngine.poll();
                } catch (...) {
                    memberLog.writeFailure("voice_cleanup_error", "speech_id=", speechId, std::current_exception());
                }
            }
            try {
                report(ticket, memberStopping ? SHUTDOWN_BUDGET : DELIVERY_BUDGET);
            } catch (...) {
                // The delivery report threw. It may already have logged a failed
                // attempt, but not this exception, so record it here.
                memberLog.writeFailure("voice_delivery_report_failed", "speech_id=", speechId, std::current_exception());
            }
            if (!error) {
                try {
                    removeCache(speechId);
                } catch (...) {
                    memberLog.writeFailure("voice_cache_error", "speech_id=", speechId, std::current_exception());
                }
            }
            try {
                memberEngine.ended(ticket);
            } catch (...) {
                memberLog.writeFailure("voice_ended_error", "speech_id=", speechId, std::current_exception());
            }
            // From here an abort must not report or end this voice again.
            memberActiveEnded = true;
            {
                std::lock_guard lock(memberMutex);
                memberActive.reset();
            }
        }
    }

    // Recovery after the worker loop ended with an exception. Under the worker mutex it sets
    // the stop flag and takes the queue and the active voice, so a racing dispatch() either
    // queued before this (and is settled here) or sees the flag and settles its own job; no
    // voice is owned twice. Each taken voice that run() had not already ended is cancelled
    // and settled as not_spoken (playback_failed), reported once with the short shutdown
    // budget, and the engine is told once that it ended; nothing is downloaded or started
    // again. Only the active voice gets a poll(), so the game thread stops a handle that is
    // still playing. Its cache file is left for the next start's sweep, because the game
    // may still hold it. At most MAX_QUEUED_VOICES + 1 reports run, so the later join is
    // bounded. The local queue is built inside the catch-all (a Debug deque allocates), so
    // ordinary throwing setup is caught. That is not a no-terminate guarantee: in MSVC Debug
    // builds a noexcept std::string move allocates and calls std::terminate if that fails,
    // and only a failure of the first small deque allocation was tested here. If the
    // queue or the mutex fails, the voices stay stranded, the stop
    // flag is still set so dispatch() stays closed, and that is logged.
    void VoicePlayer::abandonAfterAbort() noexcept {
        try {
            std::deque<std::shared_ptr<VoiceTicket>> orphans;
            std::shared_ptr<VoiceTicket>             active;
            {
                std::lock_guard lock(memberMutex);
                memberStopping = true;
                orphans.swap(memberQueue);
                active = std::move(memberActive);
            }
            if (active && memberActiveEnded) {
                active.reset();
            }
            std::size_t settled = 0;
            const auto  settle = [&](const std::shared_ptr<VoiceTicket>& argTicket, bool argActive) {
                const auto& speechId = argTicket->job().speech.speechId;
                try {
                    argTicket->cancel("playback_failed");
                    argTicket->finish(false, "playback_failed");
                    if (argActive) {
                        memberEngine.poll();
                    }
                } catch (...) {
                    memberLog.writeFailure("voice_cleanup_error", "speech_id=", speechId, std::current_exception());
                }
                try {
                    report(argTicket, SHUTDOWN_BUDGET);
                } catch (...) {
                    memberLog.writeFailure("voice_delivery_report_failed", "speech_id=", speechId, std::current_exception());
                }
                try {
                    memberEngine.ended(argTicket);
                } catch (...) {
                    memberLog.writeFailure("voice_ended_error", "speech_id=", speechId, std::current_exception());
                }
                ++settled;
            };
            if (active) {
                settle(active, true);
            }
            for (const auto& ticket : orphans) {
                settle(ticket, false);
            }
            memberActiveEnded = true;
            try {
                memberLog.write("voice_worker_recovered", "settled=" + std::to_string(settled));
            } catch (...) {
                // The count line could not be built; each voice above was already logged.
            }
        } catch (...) {
            memberStopping = true;
            memberLog.writeFailure("voice_recovery_error", {}, {}, std::current_exception());
        }
    }

    // Handles one voice until it settles: fetch, size, SHA-256 and WAV checks, an atomic
    // cache write and the game-thread start. It then waits for the game thread to settle
    // the ticket, cancelling after the deadline and settling it here if the game thread
    // does not respond in time. run() reports it and tells the engine it ended.
    void VoicePlayer::process(const std::shared_ptr<VoiceTicket>& argTicket) {
        const auto& job = argTicket->job();
        const auto  fields = "speech_id=" + job.speech.speechId + " turn_id=" + job.fences.turnId;
        const auto  settle = [&](const char* argReason) { argTicket->finish(false, argReason); };

        std::string body;
        if (memberStopping) {
            argTicket->cancel("shutdown");
        }
        if (!argTicket->cancelReason().empty()) {
            settle("cancelled");
        } else if (const auto failure = fetch(*argTicket, body); !failure.empty()) {
            settle(failure.c_str());
        } else {
            WavInfo wav;
            if (body.size() != job.speech.bytes || sha256Hex(body) != job.speech.sha256 || !parseWav(body, wav)) {
                memberLog.write("voice_audio_invalid", fields + " bytes=" + std::to_string(body.size()));
                settle("invalid_audio");
            } else if (!writeCache(job.speech.speechId, body)) {
                settle("playback_failed");
            } else {
                argTicket->setDuration(std::chrono::milliseconds(wav.durationMs));
                memberLog.write("voice_audio_ready", fields + " bytes=" + std::to_string(body.size()) + " channels=" + std::to_string(wav.channels) +
                                                    " sample_rate=" + std::to_string(wav.sampleRate) + " duration_ms=" + std::to_string(wav.durationMs));
                // Only exact all-dialogue audio may be animated; its verified bytes move to the
                // ticket for the start task, every other body is freed before playback.
                if (job.spokenAllDialogue) {
                    try {
                        argTicket->keepFacialAudio(std::move(body));
                    } catch (...) {
                        // Not kept: the line still plays, only without animation.
                    }
                }
                body.clear();
                body.shrink_to_fit();
                if (!argTicket->cancelReason().empty()) {
                    settle("cancelled");
                } else if (!memberEngine.start(argTicket)) {
                    settle("playback_failed");
                }
            }
        }

        // Active: check the game-side state every VOICE_POLL_INTERVAL until the
        // ticket settles. The worker never decides "spoken"; it only cancels.
        std::chrono::steady_clock::time_point cancelledAt{};
        bool                                  cancelSeen = false;
        while (!argTicket->waitEnded(VOICE_POLL_INTERVAL)) {
            const auto now = std::chrono::steady_clock::now();
            if (memberStopping) {
                argTicket->cancel("shutdown");
            }
            if (now >= job.deadline + DEADLINE_GRACE) {
                argTicket->cancel("playback_failed");
            }
            if (!cancelSeen && !argTicket->cancelReason().empty()) {
                cancelSeen = true;
                cancelledAt = now;
            }
            if (cancelSeen && now - cancelledAt >= CANCEL_GRACE) {
                // The game thread did not settle it in time: settle it here. The
                // next game-thread check stops the handle if one is playing.
                memberLog.write("voice_forced_settle", fields);
                argTicket->finish(false, "playback_failed");
                break;
            }
            memberEngine.poll();
        }
        // One more check, so a handle left by a forced settle is stopped (and
        // the active slot released) once the game thread runs.
        memberEngine.poll();
        memberLog.write("voice_settled", fields + " status=" + (argTicket->spoken() ? "spoken" : "not_spoken") +
                                        (argTicket->spoken() ? std::string() : " reason=" + argTicket->reason()));
    }

    // Downloads the exact audio route with the declared size as a hard cap, checking the
    // status, content type and length before any body is kept. Returns an empty string on
    // success, otherwise the delivery reason; a cancellation or stop ends the download early.
    std::string VoicePlayer::fetch(const VoiceTicket& argTicket, std::string& argBody) {
        const auto& job = argTicket.job();
        const auto  fields = "speech_id=" + job.speech.speechId;
        const auto  deadline = (std::min)(job.deadline, std::chrono::steady_clock::now() + DOWNLOAD_BUDGET);
        if (deadline <= std::chrono::steady_clock::now()) {
            memberLog.write("voice_fetch_failed", fields + " reason=deadline_passed");
            return "download_failed";
        }
        const auto expected = static_cast<std::size_t>(job.speech.bytes);
        auto       client = makeApiClient(memberApiBase, boundedTimeout(deadline, DOWNLOAD_BUDGET));
        client.set_payload_max_length(expected);
        argBody.clear();
        argBody.reserve(expected);
        bool        headerOk = false;
        bool        tooLarge = false;
        std::string headerFailure;
        const auto  response = client.Get(
            speechAudioPath(job.speech.speechId),
            [&](const httplib::Response& argResponse) {
                if (argResponse.status != 200) {
                    headerFailure = "http_status=" + std::to_string(argResponse.status);
                    return false;
                }
                const auto type = argResponse.get_header_value("Content-Type");
                if (type != "audio/wav" && type.rfind("audio/wav;", 0) != 0) {
                    headerFailure = "content_type";
                    return false;
                }
                if (argResponse.has_header("Content-Length")) {
                    const auto length = argResponse.get_header_value("Content-Length");
                    if (length != std::to_string(expected)) {
                        headerFailure = "content_length";
                        return false;
                    }
                }
                headerOk = true;
                return true;
            },
            [&](const char* argData, std::size_t argLength) {
                // The declared size is the hard cap, enforced before any growth.
                if (argLength > expected - argBody.size()) {
                    tooLarge = true;
                    return false;
                }
                if (!argTicket.cancelReason().empty() || memberStopping) {
                    return false;
                }
                argBody.append(argData, argLength);
                return true;
            });
        if (!argTicket.cancelReason().empty()) {
            return "cancelled";
        }
        if (!headerOk) {
            memberLog.write("voice_fetch_failed", fields + " " + (headerFailure.empty() ? "error=" + httplib::to_string(response.error()) : headerFailure));
            return "download_failed";
        }
        if (tooLarge) {
            memberLog.write("voice_fetch_failed", fields + " reason=oversized");
            return "invalid_audio";
        }
        if (!response || response->status != 200) {
            memberLog.write("voice_fetch_failed", fields + (response ? " http_status=" + std::to_string(response->status) : " error=" + httplib::to_string(response.error())));
            return "download_failed";
        }
        return {};
    }

    // Writes the audio to a temporary file, then renames it to <speech_id>.wav so the engine
    // never sees a partial file; failures are logged and return false.
    bool VoicePlayer::writeCache(const std::string& argSpeechId, const std::string& argBody) {
        std::error_code ec;
        std::filesystem::create_directories(memberCacheDir, ec);
        const auto target = cacheFile(argSpeechId);
        auto       temporary = target;
        temporary += ".tmp";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            if (!file || !file.write(argBody.data(), static_cast<std::streamsize>(argBody.size())) || !file.flush()) {
                file.close();
                std::filesystem::remove(temporary, ec);
                memberLog.write("voice_cache_failed", "speech_id=" + argSpeechId + " step=write");
                return false;
            }
        }
        std::filesystem::rename(temporary, target, ec);
        if (ec) {
            std::filesystem::remove(temporary, ec);
            memberLog.write("voice_cache_failed", "speech_id=" + argSpeechId + " step=rename");
            return false;
        }
        return true;
    }

    // Deletes the played speech file and its temporary file, keeping up to MAX_UNREMOVED names to retry later.
    void VoicePlayer::removeCache(const std::string& argSpeechId) {
        // Retries earlier files first; the engine may have held them open.
        std::deque<std::string> retry;
        retry.swap(memberUnremoved);
        retry.push_back(argSpeechId);
        for (const auto& id : retry) {
            std::error_code ec;
            const auto      path = cacheFile(id);
            auto            temporary = path;
            temporary += ".tmp";
            std::filesystem::remove(temporary, ec);
            ec.clear();
            std::filesystem::remove(path, ec);
            if (ec && memberUnremoved.size() < MAX_UNREMOVED) {
                memberUnremoved.push_back(id);
            }
        }
    }

    // Removes speech files left by an earlier process, looking at no more than MAX_SWEEP_ENTRIES entries.
    // Only regular files with exact speech names are removed; links and other files are skipped.
    void VoicePlayer::sweepCache() {
        // Leftovers of an earlier process: only exact speech file names.
        std::error_code ec;
        if (!std::filesystem::is_directory(memberCacheDir, ec)) {
            return;
        }
        std::size_t visited = 0;
        std::size_t removed = 0;
        for (std::filesystem::directory_iterator it(memberCacheDir, ec), end; !ec && it != end && visited < MAX_SWEEP_ENTRIES; it.increment(ec), ++visited) {
            std::error_code typeError;
            if (!it->is_regular_file(typeError) || it->is_symlink(typeError)) {
                continue;
            }
            if (speechFileName(it->path().filename().string())) {
                std::error_code removeError;
                if (std::filesystem::remove(it->path(), removeError)) {
                    ++removed;
                }
            }
        }
        if (removed > 0) {
            memberLog.write("voice_cache_swept", "removed=" + std::to_string(removed));
        }
    }

    // Posts one speech delivery report with the job's original fences, sending the same bytes
    // at most MAX_DELIVERY_POSTS times within argBudget. Every outcome is logged; a mismatched
    // acknowledgement is logged but not retried.
    void VoicePlayer::report(const std::shared_ptr<VoiceTicket>& argTicket, std::chrono::milliseconds argBudget) {
        const auto& job = argTicket->job();
        const bool  spoken = argTicket->spoken();
        json        body = {
            { "speech_id", job.speech.speechId },
            { "turn_id", job.fences.turnId },
            { "client_id", job.clientId },
            { "game_instance_id", job.fences.instanceId },
            { "context_revision", job.fences.contextRevision },
            { "load_generation", job.loadGeneration },
            { "turn_revision", job.fences.turnRevision },
            { "status", spoken ? "spoken" : "not_spoken" },
        };
        if (!spoken) {
            body["reason"] = argTicket->reason();
        }
        const auto serialized = dumpJson(body);
        const auto summary = "speech_id=" + job.speech.speechId + " turn_id=" + job.fences.turnId + " status=" + (spoken ? "spoken" : "not_spoken") +
                            (spoken ? std::string() : " reason=" + argTicket->reason());
        const auto deadline = std::chrono::steady_clock::now() + argBudget;
        // The same bytes at most MAX_DELIVERY_POSTS times; the audio is never replayed.
        for (int attempt = 1;; ++attempt) {
            auto       client = makeApiClient(memberApiBase, boundedTimeout(deadline, HTTP_MAX_TIMEOUT));
            const auto response = client.Post(DELIVERY_PATH, serialized, "application/json");
            const auto attemptField = " attempt=" + std::to_string(attempt);
            if (response && response->status == 200) {
                const bool matched = acknowledgesDelivery(parseBoundedJson(response->body), *argTicket);
                memberLog.write(matched ? "voice_delivery_posted" : "voice_delivery_ack_mismatch", summary + attemptField + " http_status=200");
                return;
            }
            if (response && !transientStatus(response->status)) {
                memberLog.write("voice_delivery_refused", summary + attemptField + " http_status=" + std::to_string(response->status));
                return;
            }
            memberLog.write("voice_delivery_failed", summary + attemptField +
                                                    (response ? " http_status=" + std::to_string(response->status) : " error=" + httplib::to_string(response.error())));
            if (attempt >= MAX_DELIVERY_POSTS || deadline - std::chrono::steady_clock::now() < DELIVERY_BACKOFF + MIN_POST_ATTEMPT) {
                memberLog.write("voice_delivery_unacknowledged", summary + attemptField);
                return;
            }
            std::this_thread::sleep_for(DELIVERY_BACKOFF);
        }
    }
}
