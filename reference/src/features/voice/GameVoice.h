// Native voiced replies inside the game: plays the verified PCM chim::VoicePlayer
// prepared as one memory-backed sound at the speaking actor, re-checks the fences and the
// target while it plays, and settles each ticket on the game thread. One instance
// is created at plugin load and never destroyed.

#pragma once

#include "context.h"
#include "features/voice/FacialAnimation.h"
#include "features/voice/VoiceTurnOwner.h"
#include "skyrim/GameState.h"
#include "transport.h"
#include "voice.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <xaudio2.h>
#include <x3daudio.h>

// The Windows audio headers import GDI's alias, which collides with CommonLib's GetObject.
#ifdef GetObject
#undef GetObject
#endif

namespace chim {
    // chim::VoicePlayer downloads and verifies the audio on its own worker and
    // retains its bytes for playback. Everything here runs on the game thread
    // unless a method says otherwise: the start task builds one XAudio2 source
    // voice, places it at the target and makes it follow the actor, then plays it;
    // a state check every 50 ms while it is active
    // (scheduled by the voice worker, at most one outstanding) re-checks the
    // fences and the target and reads the handle. The handle never leaves the
    // game thread. "spoken" requires the audio-device sample count to cover
    // every frame and an empty buffer queue, with no cancellation or failure.
    // Wall time bounds startup/playback; it never stands for processed audio.
    // Optional mouth animation (FacialAnimation) follows the same line: it is
    // prepared only for all-dialogue audio, never changes the audio or its
    // receipt, and is ended whenever this line leaves the active slot.
    class GameVoice {
    public:
        // Existing VoicePlayer cache location and identifier; playback uses verified memory.
        static constexpr auto VOICE_CACHE_DIR = "Data/Sound/CHIM4";
        static constexpr auto VOICE_RESOURCE_PREFIX = "Sound\\CHIM4\\";

        // Keeps references to the process-lifetime load state, context and log. argRunDeferred
        // applies all game-thread work whose own task could not be queued (the plugin's
        // recovery step); an ending task calls it first, so earlier endings settle in order.
        GameVoice(GameState& argState, GameContext& argContext, Log& argLog, void (*argRunDeferred)());

        GameVoice(const GameVoice&) = delete;
        GameVoice& operator=(const GameVoice&) = delete;

        // Plugin load, before the request worker starts: binds the chat panel, so no
        // voice task ever runs without it.
        void setTurnOwner(VoiceTurnOwner& argOwner) { memberTurnOwner = &argOwner; }

        // Plugin load: the voice worker whose queued voices stopTurn() also cancels.
        void setPlayer(VoicePlayer* argPlayer) { memberPlayer = argPlayer; }

        // The engine seam the voice worker schedules its game-thread tasks through.
        VoiceEngine& engine() { return memberEngine; }

        // No automatic recording until every native output reservation is proven released.
        std::optional<std::uint64_t> captureQuietRevision() const {
            return memberPlayer ? memberPlayer->outputGate().quietRevision() : std::nullopt;
        }

        // Missing output lifecycle or uncertain cleanup keeps AUTO unavailable.
        bool captureOutputReliable() const { return memberPlayer && memberPlayer->outputGate().reliable(); }

        // Game thread: one state check; terminal cleanup synchronizes with the audio reader.
        void step();

        // Game thread: a menu that closes the chat panel also stops any voice,
        // including one not owned by the panel.
        void onMenu(std::string_view argMenu, bool argOpening);

        // Game thread: stops the voice of this turn at once, queued or active.
        void stopTurn(const std::string& argTurnId, const char* argReason);

        // Game thread, from the plugin's recovery step: settles the endings whose task could
        // not be queued, oldest first.
        void applyDeferredEnds();

    private:
        // One source voice and its immutable verified WAV. The audio callback only records
        // errors; all creation, observations, positioning and destruction use the game thread.
        struct Playback final : IXAudio2VoiceCallback {
            explicit Playback(std::string argBytes);
            ~Playback();
            Playback(const Playback&) = delete;
            Playback& operator=(const Playback&) = delete;
            // DestroyVoice synchronizes with audio processing before bytes/callback can die.
            void destroy() noexcept;
            // Processing passes require no game work; callbacks never call game APIs or log.
            void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) noexcept override {}
            // The game-thread poll observes progress directly.
            void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() noexcept override {}
            // Completion uses the retained frame count, not an event delivered on another thread.
            void STDMETHODCALLTYPE OnStreamEnd() noexcept override {}
            // Submission ownership already retains the buffer.
            void STDMETHODCALLTYPE OnBufferStart(void*) noexcept override {}
            // The source retains bytes until its synchronized destruction.
            void STDMETHODCALLTYPE OnBufferEnd(void*) noexcept override {}
            // Speech never loops.
            void STDMETHODCALLTYPE OnLoopEnd(void*) noexcept override {}
            // Defer failure settlement to the game thread without logging or taking a lock.
            void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT argError) noexcept override { error = argError; }
            std::string bytes;
            WavInfo format;
            IXAudio2SourceVoice* source = nullptr;
            std::atomic<HRESULT> error{ S_OK };
        };
        static void stopHandle(Playback& argHandle, const std::shared_ptr<VoiceTicket>& argTicket) noexcept;

        // Lazily creates the process-lifetime Windows audio endpoint, with no resource-file lookup.
        HRESULT prepareAudio();
        // Positions mono speech from the current actor and player, without a new update worker.
        HRESULT positionAudio(Playback& argPlayback, RE::Actor& argActor);

        // Schedules game-thread work only; never waits.
        class Engine final : public VoiceEngine {
        public:
            // Keeps a reference to the voice that owns this engine.
            explicit Engine(GameVoice& argOwner) : memberOwner(argOwner) {}

            // Queues the start task. Returns false when it cannot be queued, so the worker settles the ticket; a
            // failed AddTask writes a log line, but a missing SKSE task interface returns false without one.
            bool start(const std::shared_ptr<VoiceTicket>& argTicket) override;

            // Queues one state check unless one is already outstanding; a failed queue is logged and the worker polls again later.
            void poll() override;

            // Queues the ending task. If that fails, the ticket is kept for the
            // game thread instead: its cleanup is never run here and never skipped.
            void ended(const std::shared_ptr<VoiceTicket>& argTicket) override;

        private:
            GameVoice& memberOwner;
        };

        // The one sound being played and what the state checks observed of it.
        struct ActiveVoice {
            std::shared_ptr<VoiceTicket>          ticket;
            std::unique_ptr<Playback>             handle;
            std::chrono::steady_clock::time_point started;
            // True once destruction ran or playback ended on its own, so a cleanup that runs
            // again after a later step threw never stops this handle a second time.
            bool                                  stopped = false;
            // The BFA line of this voice; empty when none was accepted. Ended once with the voice.
            FacialLine                            facial{};
        };

        // Ended tickets kept while their game-thread task could not be queued.
        static constexpr std::size_t MAX_DEFERRED_VOICE_ENDS = 8;

        // Game thread: why the voice must not (continue to) play, or nullptr.
        // argActor receives the resolved target when it may.
        const char* fenceFailure(const VoiceJob& argJob, RE::Actor** argActor);

        // Logs a voice event with the ticket's speech and turn IDs and optional extra fields.
        void logVoice(const char* argEvent, const VoiceTicket& argTicket, const std::string& argExtra = {});

        // Game thread: settles and releases the active voice, stopping its handle.
        void endActive(const char* argReason);

        // Game thread, from a state check that still sees the voice playing: drives the BFA clock
        // from the observed playback and logs newly observed BFA events. Never affects the audio.
        void followFacial(ActiveVoice& argVoice, double argPlayedSeconds) noexcept;

        // Game thread: the start task of one ticket.
        void startTicket(const std::shared_ptr<VoiceTicket>& argTicket);

        // Game thread: the voice worker finished with this ticket.
        void settleEnded(const std::shared_ptr<VoiceTicket>& argTicket);

        // Any thread: keeps an ended ticket for applyDeferredEnds().
        void deferEnd(const std::shared_ptr<VoiceTicket>& argTicket);

        // Any thread: stores argTicket in the bounded ending list, dropping the oldest when it is
        // full. argRetried marks an ending whose settlement already failed once. True when one was dropped.
        bool keepEnd(const std::shared_ptr<VoiceTicket>& argTicket, bool argRetried);

        // Game thread, inside the catch of a start or state-check task: settles argTicket as
        // playback_failed and, only while it is still the active voice, stops its handle and
        // releases its voice turn. argTicket may be null when no voice was active.
        void failVoiceTask(const char* argEvent, const std::shared_ptr<VoiceTicket>& argTicket) noexcept;

        // Game thread, inside the catch after settling an ending threw: keeps the exact ticket
        // for one retry in the next applyDeferredEnds(). When argRetried (that retry also threw),
        // the ending is given up: only the capture hold is marked uncertain and it is logged once.
        void retryEnd(const std::shared_ptr<VoiceTicket>& argTicket, bool argRetried) noexcept;

        GameState&                 memberState;
        GameContext&               memberContext;
        Log&                       memberLog;
        void                       (*memberRunDeferred)();
        VoiceTurnOwner*            memberTurnOwner = nullptr;  // bound once at plugin load
        VoicePlayer*               memberPlayer = nullptr;     // set once at plugin load; null without requests
        Engine                     memberEngine{ *this };
        IXAudio2*                  memberAudio = nullptr;
        IXAudio2MasteringVoice*     memberMaster = nullptr;
        X3DAUDIO_HANDLE            memberSpatial{};
        std::uint32_t              memberChannels = 0;
        std::optional<ActiveVoice> memberActiveVoice;  // game thread only
        std::atomic<bool>          memberPollQueued{ false };

        // Ended tickets whose game-thread task could not be queued, oldest first.
        // A fixed array, so keeping one never allocates storage while memory is short;
        // the failure report deferEnd() writes afterwards may still allocate.
        // Guarded by memberDeferredMutex; drained by applyDeferredEnds().
        std::mutex                                                     memberDeferredMutex;
        std::array<std::shared_ptr<VoiceTicket>, MAX_DEFERRED_VOICE_ENDS> memberDeferredEnds;
        std::array<bool, MAX_DEFERRED_VOICE_ENDS>                      memberDeferredRetried{};  // same index as memberDeferredEnds
        std::size_t                                                    memberDeferredCount = 0;
        std::atomic<bool>                                              memberEndsDeferred{ false };
    };
}
