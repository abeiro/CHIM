// Voiced replies: validation of the speech metadata and WAV audio, the shared
// VoiceTicket state, the VoiceEngine interface the plugin implements on the game
// thread, and VoicePlayer, the single worker that downloads, caches, plays and
// reports each speech.

#pragma once

#include "requests.h"
#include "transport.h"
#include "features/voiceinput/VoiceOutputGate.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace chim {
    // Limits on one voiced reply's audio, matching the server's speech rules.
    constexpr std::uint64_t MAX_SPEECH_BYTES = 16ULL * 1024 * 1024;
    constexpr std::uint32_t MIN_SPEECH_SAMPLE_RATE = 8000;
    constexpr std::uint32_t MAX_SPEECH_SAMPLE_RATE = 48000;
    constexpr std::uint32_t MAX_SPEECH_SECONDS = 120;
    // A stopped voice counts as spoken only when the playback proven by the
    // game-thread checks covers the file's duration minus this polling
    // tolerance (two 50 ms check intervals plus 50 ms of scheduling slack),
    // capped at half the duration so one observed check never stands for a
    // short clip (see classifyVoice).
    constexpr std::chrono::milliseconds VOICE_COMPLETION_TOLERANCE{ 150 };
    // Upper bound on the synthesized text a job keeps; it covers the reply and
    // progressive line limits that are validated before any job is built.
    constexpr std::size_t MAX_VOICE_TEXT_BYTES = 2048;

    // "speech_" + 32 lowercase hex characters.
    bool validSpeechId(std::string_view argId);
    // The only audio route ever fetched for a speech ID.
    std::string speechAudioPath(std::string_view argSpeechId);
    // One of cancelled, context_changed, target_unavailable, download_failed,
    // invalid_audio, playback_failed, shutdown.
    bool validDeliveryReason(std::string_view argReason);

    // Validated reply.speech metadata of a chim.dialogue_turn/1 body.
    struct SpeechMeta {
        std::string   speechId;
        std::string   sha256;  // 64 lowercase hex characters
        std::uint64_t bytes = 0;
    };

    // Format of a validated PCM16 RIFF/WAVE file.
    struct WavInfo {
        std::uint16_t channels = 0;
        std::uint32_t sampleRate = 0;
        std::uint32_t dataBytes = 0;
        std::uint32_t dataOffset = 0;  // first PCM byte in the validated RIFF buffer
        std::uint32_t durationMs = 0;  // rounded up
    };

    // Exact RIFF/WAVE PCM (format 1), 16-bit, mono, 8000-48000 Hz, one fmt
    // chunk before one non-empty data chunk of whole frames, every chunk inside
    // the file, RIFF size equal to the file size, at most MAX_SPEECH_SECONDS
    // (compared exactly in frames, so no rounding admits a longer file).
    bool parseWav(std::string_view argBytes, WavInfo& argInfo);

    // Portable SHA-256 as 64 lowercase hex characters.
    std::string sha256Hex(std::string_view argBytes);

    // One step of the local playback state machine, decided only from what
    // the engine handle reported on the game thread:
    //  - before playback was ever observed: a valid playing handle is observed
    //    (continue); an invalid handle, or no playback within a_startupLimit,
    //    is not_spoken;
    //  - after it was observed: still playing continues. Not playing any more
    //    (stopped, or a handle the engine invalidated) is spoken only when the
    //    proven playback (device samples, or first to latest playing check) plus
    //    min(VOICE_COMPLETION_TOLERANCE, duration / 2) covers the file's
    //    duration; anything shorter
    //    is an early stop and not_spoken. A stop is never inferred from time.
    //  - past the playback deadline it is always not_spoken.
    // Cancellation and fence failures are decided by the caller before this.
    struct VoiceObservation {
        bool                      valid = false;
        bool                      playing = false;
        bool                      observedBefore = false;
        bool                      pastDeadline = false;
        std::chrono::milliseconds sinceStart{ 0 };
        std::chrono::milliseconds startupLimit{ 0 };
        std::chrono::milliseconds playedFor{ 0 };  // proven processed duration, never elapsed startup time
        std::chrono::milliseconds duration{ 0 };   // the validated file's duration
    };
    enum class VoiceStep {
        CONTINUE,
        SPOKEN,
        NOT_SPOKEN  // the caller stops its handle
    };
    VoiceStep classifyVoice(const VoiceObservation& argObservation, bool& argNowObserved, std::string& argReason);

    // Everything a voiced reply needs, copied on the request worker from the
    // validated turn. The fences, client and load generation are the turn's
    // original values and are reported as such even after a disconnect.
    struct VoiceJob {
        TurnFences                            fences;
        std::string                           clientId;
        std::uint32_t                         loadGeneration = 0;
        std::uint32_t                         rid = 0;
        ReferenceProvenance                   provenance;
        SpeechMeta                            speech;
        bool                                  progressive = false; // the owner closes the whole sequence separately
        std::chrono::steady_clock::time_point deadline;  // the turn's local deadline (generation + TTS + playback)
        // Exact text the audio was synthesized from, copied from the validated turn; never rebuilt from the displayed prefix.
        std::string                           spokenText;
        // True only when every role in this audio is dialogue; mixed audio still plays but is not eligible for mouth animation.
        bool                                  spokenAllDialogue = false;

        // Request worker, before dispatch. Keeps the text only when it is non-empty and within
        // MAX_VOICE_TEXT_BYTES; otherwise nothing is kept and the audio is marked ineligible.
        // Text is never truncated. Returns false when the text was refused so the caller can log it.
        bool setSpokenText(std::string argText, bool argAllDialogue) {
            const bool fits = !argText.empty() && argText.size() <= MAX_VOICE_TEXT_BYTES;
            spokenText = fits ? std::move(argText) : std::string();
            spokenAllDialogue = fits && argAllDialogue;
            return fits;
        }
    };

    // Thread-safe state shared by the voice worker and the game thread. The
    // first finish() wins and is final. A cancellation requested before
    // finish() turns any later "spoken" into not_spoken with its reason, so
    // spoken is never reported once anyone asked to stop.
    class VoiceTicket {
    public:
        // Creates the ticket for one accepted job; argSequence orders tickets by dispatch.
        // argSequenceLine is set only on a sequence ending: the progressive line that was current when it ended.
        VoiceTicket(VoiceJob argJob, std::string argResourcePath, std::uint64_t argSequence = 0, std::optional<bool> argSequenceResult = std::nullopt,
            std::shared_ptr<VoiceOutputHold> argOutputHold = {}, std::shared_ptr<VoiceTicket> argSequenceLine = {});

        // Game thread, after Stop: only a successful, valid and non-playing acknowledgement can allow AUTO.
        // The stop is reported as unconfirmed only when Play() was attempted and argValidBefore
        // (the handle was valid just before Stop); a never-played or already-invalid handle only keeps the hold.
        void observeOutputStop(bool argStopped, bool argValid, bool argPlaying, bool argValidBefore) const noexcept {
            if (!argStopped || !argValid || argPlaying) {
                if (memberOutputHold) { memberOutputHold->markUncertain(); }
                if (argValidBefore && memberPlayAttempted.load()) { memberStopUncertain = true; }
            }
        }
        // Game thread, immediately before Play(): later stops of this ticket's handle may be reported.
        void markPlayAttempted() const noexcept { memberPlayAttempted = true; }
        // True once a stop of this ticket's attempted sound could not be confirmed; it never clears.
        [[nodiscard]] bool stopUncertain() const noexcept { return memberStopUncertain.load(); }

        // Present only on a control-only sequence ending; it is never audio playback evidence.
        [[nodiscard]] std::optional<bool> sequenceResult() const { return memberSequenceResult; }
        // On a sequence ending only: the current progressive line it closes, or null. Never a receipt or playback evidence.
        [[nodiscard]] const std::shared_ptr<VoiceTicket>& sequenceLine() const { return memberSequenceLine; }

        // The validated job; it never changes.
        [[nodiscard]] const VoiceJob&    job() const { return memberJob; }
        // Dispatch order: a higher sequence is a newer job.
        [[nodiscard]] std::uint64_t      sequence() const { return memberSequence; }
        // Game-relative resource path of the cached file (e.g. Sound\CHIM4\<id>.wav).
        [[nodiscard]] const std::string& resourcePath() const { return memberResourcePath; }

        // Any thread. The first reason is kept; no effect once finished.
        void                      cancel(std::string_view argReason);
        // The first cancellation reason, or empty when not cancelled.
        [[nodiscard]] std::string cancelReason() const;

        // Game thread, immediately before building the sound: false once
        // cancelled or finished, so a late start task never plays.
        bool claimStart();
        // Game thread: records that the engine reported the sound playing.
        void markPlaying();
        // True once playback has been observed.
        [[nodiscard]] bool playingObserved() const;

        // The validated file's duration, used to decide whether playback finished.
        void                      setDuration(std::chrono::milliseconds argDuration);
        [[nodiscard]] std::chrono::milliseconds duration() const;

        // Voice worker, after size, SHA-256 and WAV checks: keeps at most MAX_SPEECH_BYTES
        // for game-thread memory playback and, for eligible dialogue, mouth animation.
        void                      keepAudio(std::string argAudio);
        // Game-thread start task, or the voice worker once process() returned: moves the kept
        // bytes out (empty when none). Playback owns them until its source voice is destroyed.
        std::string               takeAudio();

        // First call wins. Returns true when this call settled the ticket.
        bool finish(bool argSpoken, std::string argReason);
        // The settled state; spoken() and reason() are final once ended() is true.
        [[nodiscard]] bool        ended() const;
        [[nodiscard]] bool        spoken() const;
        [[nodiscard]] std::string reason() const;
        // Waits up to argWait; true once finished.
        bool waitEnded(std::chrono::milliseconds argWait);

    private:
        const VoiceJob            memberJob;
        const std::string         memberResourcePath;
        const std::uint64_t       memberSequence;
        const std::optional<bool> memberSequenceResult;
        const std::shared_ptr<VoiceOutputHold> memberOutputHold;
        const std::shared_ptr<VoiceTicket> memberSequenceLine;  // immutable; set only on a sequence ending
        mutable std::atomic<bool> memberPlayAttempted{ false };  // set only by markPlayAttempted; not guarded by memberMutex
        mutable std::atomic<bool> memberStopUncertain{ false };  // set only by observeOutputStop; not guarded by memberMutex
        mutable std::mutex        memberMutex;
        std::condition_variable   memberCv;
        std::string               memberCancelReason;
        bool                      memberClaimed = false;
        bool                      memberObserved = false;
        bool                      memberEnded = false;
        bool                      memberSpoken = false;
        std::string               memberReason;
        std::chrono::milliseconds memberDuration{ 0 };
        std::string               memberAudio;  // verified WAV bytes kept until the start task; guarded by memberMutex
    };

    // Game-side playback, implemented by the plugin. Every method only
    // schedules game-thread work and returns at once; it never waits.
    class VoiceEngine {
    public:
        virtual ~VoiceEngine() = default;
        // Schedules the start task. False when nothing was scheduled.
        virtual bool start(const std::shared_ptr<VoiceTicket>& argTicket) = 0;
        // Schedules one state check of the active voice unless one is already
        // outstanding. Also used after a forced finish, so a playing handle is
        // stopped as soon as the game thread runs again.
        virtual void poll() = 0;
        // The ticket's outcome was reported (or reporting gave up). Never waits.
        virtual void ended(const std::shared_ptr<VoiceTicket>& argTicket) = 0;
    };

    // The single native voice worker: at most one active voice and a bounded
    // queue (MAX_QUEUED_VOICES). Per job: bounded download of the exact audio
    // route from the configured API base (no redirects, the declared size as
    // the hard cap during streaming), size + SHA-256 + WAV checks, an atomic
    // cache write of <speech_id>.wav into argCacheDir, the game-thread start,
    // state checks every VOICE_POLL_INTERVAL while active (none while idle),
    // then one speech delivery report with the job's original fences. Disk and
    // HTTP run on this worker only. A speech ID is accepted at most once per
    // process. Only files named speech_<32 hex>.wav(.tmp) are ever removed.
    class VoicePlayer {
    public:
        // Stores the settings; nothing runs until start().
        VoicePlayer(std::string argApiBase, Log& argLog, VoiceEngine& argEngine, std::filesystem::path argCacheDir, std::string argResourcePrefix);
        // Stops and joins the worker.
        ~VoicePlayer();

        VoicePlayer(const VoicePlayer&) = delete;
        VoicePlayer& operator=(const VoicePlayer&) = delete;

        // Starts the worker; false, with a log line, when the thread cannot be created.
        bool start();
        // Cancels with "shutdown", reports with a short budget and joins.
        void stop();

        // Request worker: true when this speech ID was already accepted.
        [[nodiscard]] bool seen(const std::string& argSpeechId);
        // Request worker, after the reply text was presented. Never waits for
        // playback. When it cannot queue (also when the worker never started),
        // the job is settled as not_spoken (playback_failed) and reported on the
        // calling thread (bounded).
        std::shared_ptr<VoiceTicket> dispatch(VoiceJob argJob);
        // Request worker: releases sequence ownership without reporting another speech receipt.
        // argLine is the sequence's current line ticket (may be null); the game thread stops or cancels
        // that exact line before the ending is classified, and its unconfirmed stop makes the ending uncertain.
        void endSequence(const VoiceJob& argLast, bool argSpoken, const std::string& argReason, std::shared_ptr<VoiceTicket> argLine,
            std::shared_ptr<VoiceOutputHold> argOutputHold = {});

        // Shared native output lifetime; no sound/engine reads occur through this gate.
        VoiceOutputGate& outputGate() { return memberOutputGate; }
        // Request worker, when the voiced reply was truthfully not presented
        // (the claim never happened): accepts the speech ID once, settles it as
        // not_spoken with argReason and reports it on the calling thread with the
        // same bounded retries as dispatch(). Nothing is downloaded, queued or
        // started, and no active or queued voice is touched. A speech ID that
        // was already accepted is ignored.
        void refuse(VoiceJob argJob, std::string_view argReason);
        // Any thread: cancels the queued or active voice of this turn.
        void cancelTurn(const std::string& argTurnId, std::string_view argReason);

    private:
        // Worker loop: one voice at a time from the queue.
        void run();
        // Downloads, checks, caches and starts one voice, then follows it until it settles; run() reports it.
        void process(const std::shared_ptr<VoiceTicket>& argTicket);
        // Returns an empty string on success, otherwise a delivery reason.
        std::string fetch(const VoiceTicket& argTicket, std::string& argBody);
        // Writes the audio to <speech_id>.wav through a temporary file.
        bool        writeCache(const std::string& argSpeechId, const std::string& argBody);
        // Deletes a played file, retrying files the engine still held.
        void        removeCache(const std::string& argSpeechId);
        // Removes speech files left by an earlier process.
        void        sweepCache();
        // Posts the speech delivery report with bounded retries.
        void        report(const std::shared_ptr<VoiceTicket>& argTicket, std::chrono::milliseconds argBudget);
        // Worker thread, after run() ended with an exception: closes dispatch and
        // settles, reports and ends each voice the worker still owned, once.
        void abandonAfterAbort() noexcept;
        // Caller holds memberMutex. False when the speech ID was already accepted;
        // otherwise remembers it and numbers a new ticket into argTicket.
        bool acceptLocked(VoiceJob& argJob, std::shared_ptr<VoiceTicket>& argTicket);
        // The cache path of a speech ID.
        std::filesystem::path cacheFile(const std::string& argSpeechId) const;

        std::string                              memberApiBase;
        VoiceOutputGate                          memberOutputGate;
        Log&                                     memberLog;
        VoiceEngine&                             memberEngine;
        const std::filesystem::path              memberCacheDir;
        const std::string                        memberResourcePrefix;
        std::mutex                               memberMutex;
        std::condition_variable                  memberCv;
        std::deque<std::shared_ptr<VoiceTicket>> memberQueue;   // guarded by memberMutex
        std::shared_ptr<VoiceTicket>             memberActive;  // guarded by memberMutex
        std::deque<std::string>                  memberSeen;    // guarded by memberMutex; bounded, oldest evicted
        std::uint64_t                            memberSequence = 0;  // guarded by memberMutex
        std::deque<std::string>                  memberUnremoved;  // worker only: cache files a later pass retries
        bool                                     memberActiveEnded = false;  // worker only: the active voice was reported and ended
        std::atomic<bool>                        memberStopping{ false };
        std::thread                              memberWorker;
    };
}
