// One bounded capture/transcription owner and injectable audio/HTTP seams. AUTO remains unavailable until its arming path exists.
#pragma once

#include "context.h"
#include "features/voiceinput/VoiceOutputGate.h"
#include "features/voiceinput/AutomaticSegment.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <deque>
#include <vector>

namespace chim {
    enum class VoiceInputMode { PTT, AUTO };

    struct TranscriptionRequest {
        std::string id;
        ContextSnapshot context;
        std::uint32_t targetRid = 0;
        std::uint64_t session = 0;
        std::uint64_t generation = 0;
        std::uint64_t issuedAtMs = 0;
        VoiceInputMode mode = VoiceInputMode::PTT; // local ownership only; never sent to the server
        std::uint64_t outputRevision = 0;
        AutomaticCapturePolicy automatic;
    };

    struct CaptureResult {
        std::vector<std::uint8_t> pcm;
        std::string reason;
        bool cleanupBlocked = false;
        bool automaticComplete = false;
    };

    class AudioCapture {
    public:
        // Resources belong to the capture implementation, not the panel/game thread.
        virtual ~AudioCapture() = default;
        // Called only on the worker. Release finalizes; cancel discards; started follows actual device start.
        virtual CaptureResult record(const std::atomic<bool>& argRelease, const std::atomic<bool>& argCancel, const std::atomic<std::int64_t>& argReleaseNs,
            const std::function<void()>& argStarted) = 0;
        // An adapter without a real shared-device automatic path must remain unavailable.
        virtual CaptureResult recordAutomatic(const AutomaticCapturePolicy&, const std::atomic<bool>&, const std::function<void(bool)>&) {
            return {{}, "automatic_capture_unavailable", false, false};
        }
    };

    struct TranscriptionReply {
        std::string state = "invalid";
        std::string text;
    };

    class TranscriptionTransport {
    public:
        // Test implementations need not construct any network client.
        virtual ~TranscriptionTransport() = default;
        // Local prerequisites only; no recognizer call or readiness reservation.
        virtual bool ready() = 0;
        // Exactly one upload attempt; a missing acknowledgement is an unknown outcome, never a retry.
        virtual TranscriptionReply submit(const TranscriptionRequest& argRequest, const std::vector<std::uint8_t>& argPcm) = 0;
        // Read only the exact original job, bounded by remaining local TTL.
        virtual TranscriptionReply poll(const TranscriptionRequest& argRequest, std::chrono::milliseconds argBudget) = 0;
        // Best effort using original metadata, including the original issue timestamp.
        virtual void cancel(const TranscriptionRequest& argRequest) = 0;
    };

    class TranscriptionHttp final : public TranscriptionTransport {
    public:
        // The API base is trusted startup configuration; pages and transcripts cannot choose it.
        explicit TranscriptionHttp(std::string argApiBase);
        // The fixed readiness route never sends audio or provider credentials.
        bool ready() override;
        // Builds canonical PCM16 WAV/base64 off the game thread.
        TranscriptionReply submit(const TranscriptionRequest& argRequest, const std::vector<std::uint8_t>& argPcm) override;
        // Rejects mismatched request echoes and malformed/unbounded text.
        TranscriptionReply poll(const TranscriptionRequest& argRequest, std::chrono::milliseconds argBudget) override;
        // No retry or raw response/exception logging.
        void cancel(const TranscriptionRequest& argRequest) override;

    private:
        std::string apiBase;
    };

    class VoiceClock {
    public:
        // A fake clock controls bounded lifecycle probes without sleeping for recording/TTL limits.
        virtual ~VoiceClock() = default;
        // Monotonic deadlines never depend on system clock corrections.
        virtual std::chrono::steady_clock::time_point now() const;
        // Unix milliseconds are sampled once after release, immediately before admission.
        virtual std::uint64_t unixMs() const;
    };

    struct VoiceInputResult {
        TranscriptionRequest request;
        std::string text;
        std::string reason;
    };

    struct VoiceInputView {
        bool busy = false;
        std::string state = "idle";
        std::string reason;
        bool automatic = false;
    };

    class VoiceInput final {
    public:
        // argPulse queues at most one game-thread fence/focus check; false cancels fail-closed.
        VoiceInput(AudioCapture& argCapture, TranscriptionTransport& argTransport, const VoiceClock& argClock,
            std::function<bool()> argPulse, std::function<bool()> argForeground, VoiceOutputGate* argOutput = nullptr);
        // External/test shutdown only; never destroy/join this process-lifetime owner in DllMain or a game callback.
        ~VoiceInput();
        VoiceInput(const VoiceInput&) = delete;
        VoiceInput& operator=(const VoiceInput&) = delete;
        // Exact original native ownership; issue time is assigned later and is not a new owner.
        static bool sameOwner(const TranscriptionRequest& argExpected, const TranscriptionRequest& argObserved);
        // Plugin-load thread startup. Opening a microphone is not part of start().
        bool start();
        // Non-game-thread teardown. Driver calls are not promised a hard deadline.
        void stop();
        // Nonblocking one-slot admission; repeats/new capture while draining or awaiting consumption are refused.
        bool begin(TranscriptionRequest argRequest);
        // Latches release even during readiness/device startup. Never waits or encodes.
        void release();
        // A delayed manual key-up cannot finalize a newer automatic segment.
        bool releaseOwner(const TranscriptionRequest& argExpected);
        // Invalidates local publication before worker/device/server cleanup. Never waits.
        void cancel();
        // An old AUTO mute/cleanup may cancel only the exact mode and generation it owned.
        bool cancelOwner(const TranscriptionRequest& argExpected);
        // Discard only this AUTO slot after cleanup; late work cannot affect manual capture.
        bool discardAutomatic(const TranscriptionRequest& argExpected);
        // Reuses the watcher only while explicitly armed; OFF has no periodic wakeups.
        void watchAutomatic(bool argArmed);
        // False after foreground/task failure; returning focus never rearms it.
        bool automaticWatchCurrent() const noexcept { return automaticWatch.load(); }
        // Used before another listen; the worker also enforces these limits before every upload.
        bool automaticQuotaExhausted(std::uint64_t argArm) const;
        // AUTO publication is fenced even when a newer output has already finished again.
        bool outputCurrent(const TranscriptionRequest& argRequest) const noexcept;
        // A bounded state copy, with no audio/transcript/endpoint fields.
        VoiceInputView view() const;
        // Game thread consumes exactly once, before revalidation and attempted existing-chat submission.
        std::optional<VoiceInputResult> takeResult();

    private:
        // Owns capture, encoding and job transport outside every mutex.
        void run();
        // While a slot is owned, schedules bounded fence/focus checks even during blocked HTTP/device calls.
        void watch();
        // Processes one immutable original target/session/load/capture generation.
        VoiceInputResult process(TranscriptionRequest argRequest);
        // State updates never invoke callbacks or perform I/O under the owner mutex.
        void state(const char* argState);
        // Cancellation-aware poll spacing, using a condition variable rather than busy waiting.
        bool wait(std::chrono::milliseconds argDuration);
        // Counts attempts before upload; no refund for an ambiguous acknowledgement or provider failure.
        bool reserveAutomaticUpload(const TranscriptionRequest& argRequest);

        AudioCapture& capture;
        TranscriptionTransport& transport;
        const VoiceClock& clock;
        VoiceOutputGate* output = nullptr; // process lifetime, fixed before startup
        std::deque<std::chrono::steady_clock::time_point> automaticUploads; // at most3, same owner mutex
        std::uint64_t uploadArm = 0;
        unsigned armUploads = 0;
        std::function<bool()> pulse;
        std::function<bool()> foreground; // bounded OS-only guard; never engine/Prisma reads on this thread
        mutable std::mutex mutex;
        std::condition_variable cv;
        std::optional<TranscriptionRequest> job;
        std::optional<VoiceInputResult> result;
        std::string status = "idle";
        std::string reason;
        bool blocked = false;
        bool discardJob = false;
        bool running = false;
        std::atomic<bool> stopping{false};
        std::atomic<bool> automaticWatch{false};
        std::atomic<bool> released{false};
        std::atomic<std::int64_t> releaseNs{0};
        std::atomic<bool> cancelled{false};
        std::thread worker;
        std::thread watcher;
    };
}
