// Open mic: hands-free speech input. While open mic is on, a listener thread streams the microphone
// through a SpeechSegmenter; when the player starts speaking, the game thread starts a push-to-talk take
// for that utterance (same listener choice, NPC hold, upload, cancellation and delivery as a held key),
// and the finished utterance is handed to that take instead of a key-held recording. NPC voices are not
// listened to: with the "gate" policy nothing new starts while an NPC line plays; with "barge_in" only
// clear, sustained speech starts one, which then interrupts the NPC. Settings come from the server
// (GET /api/v1/speech/open-mic); [Voice] OpenMicKey mutes and unmutes. See docs/design/open-mic.md.

#pragma once

#include "audio/SpeechSegmenter.h"
#include "net/ApiClient.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace chim {
    // The utterance a take receives: a complete WAV and what the segmenter measured.
    struct OpenMicUtterance {
        std::string wav;
        double      seconds = 0;
        int         speechMs = 0;
        float       speechDbfs = SpeechSegmenter::SILENCE_DBFS;
        int         peak = 0;
        bool        reachedLimit = false;
    };

    class OpenMic {
    public:
        static constexpr auto SETTINGS_PATH = "/api/v1/speech/open-mic";
        // Sent with an open mic upload so the server counts it against its per-minute cap.
        static constexpr auto INPUT_SOURCE_HEADER = "X-Chim-Input-Source";
        static constexpr auto INPUT_SOURCE = "open_mic";
        // NPC audio counts as playing for this long after its line stops (room echo, speaker latency).
        static constexpr auto NPC_TAIL = std::chrono::milliseconds(300);
        // A take waits at most this long for its utterance to end; the segmenter ends one at 15 s.
        static constexpr auto UTTERANCE_WAIT = std::chrono::seconds(20);
        // An onset or finished utterance the game thread has not taken by then is dropped.
        static constexpr auto ONSET_TIMEOUT = std::chrono::seconds(2);
        // After the microphone fails, it is opened again no sooner than this.
        static constexpr auto RETRY_DELAY = std::chrono::seconds(5);
        // The same problem notice is shown at most this often.
        static constexpr auto NOTICE_INTERVAL = std::chrono::seconds(30);

        // What the HUD shows.
        enum class State { OFF, MUTED, PAUSED, LISTENING, HEARING, TRANSCRIBING };

        static OpenMic& get();

        // kDataLoaded: starts the listener thread when [Voice] OpenMicKey is set. It stays idle until the
        // server reports open mic enabled. Returns false when open mic support stays off.
        bool start();
        bool installed() const { return running.load(); }

        // Reads the server settings (any thread). Called after a compatible handshake that reports
        // open_mic, and after the in-game Settings window saves. A server without open_mic turns it off.
        void refreshSettings(const char* argReason);
        // The connection was lost or the server is not compatible: open mic stops listening.
        void onServerLost();

        // Game thread: [Voice] OpenMicKey went down outside menus and the chat.
        void toggleMute();

        // Any thread, from the menu listener: a menu opened, so listening pauses until the next player update.
        void onGameMenuOpened();

        // Game thread, after each player update: works out whether listening is paused, hands a new onset to
        // PushToTalk, and updates the HUD state.
        void onInputPoll();

        // Push-to-talk worker: waits until utterance argId ends, is discarded, or argStill returns false.
        // Returns the utterance once, or nothing.
        std::optional<OpenMicUtterance> awaitUtterance(std::uint64_t argId, const std::function<bool()>& argStill);

        // Push-to-talk worker: a take for utterance argId started or ended its upload.
        void setTranscribing(std::uint64_t argId, bool argTranscribing);

        // Any thread: the state the HUD shows, as one of "off", "muted", "paused", "listening", "hearing", "transcribing".
        const char* stateName() const;

        // Any thread: true while open mic is listening or has an utterance in progress.
        bool listening() const;

        // Any thread: the server's NPC voice policy is barge_in.
        bool bargeIn() const;

        // Any thread: shows "CHIM: argText" on the game thread, at most once per NOTICE_INTERVAL for the same text.
        void notice(const std::string& argText);

    private:
        struct Settings {
            bool        serverReady = false;
            bool        enabled = false;
            bool        sttReady = false;
            bool        bargeIn = false;
            bool        pauseInCombat = false;
            bool        loudnessSpeechMode = false;
            std::string deviceId;
            int         maxPerMinute = 12;
            SegmenterSettings segmenter;
        };

        OpenMic() = default;

        // Listener thread: opens the microphone while open mic is wanted and feeds the segmenter.
        void run();
        // Listener thread: one block of samples from the microphone.
        void onSamples(const std::int16_t* argSamples, std::size_t argCount);
        // Under mutex: open mic should be listening now.
        bool wantedLocked() const;
        void storeSettings(const ApiResponse& argResponse, const char* argReason);

        mutable std::mutex      mutex;
        std::condition_variable wakeUp;
        // Under mutex.
        Settings                settings;
        std::uint64_t           settingsGeneration = 0;
        bool                    muted = false;
        // The utterance in progress (from onset) and the last one finished; 0 when none.
        std::uint64_t           onsetId = 0;
        std::chrono::steady_clock::time_point onsetAt;
        bool                    onsetClaimed = false;
        // The onset came over an NPC line with barge-in allowed, so its take starts at once.
        bool                    onsetStrict = false;
        std::chrono::steady_clock::time_point finishedAt;
        // The finished utterance was already given to a take, or refused.
        bool                    finishedClaimed = true;
        std::uint64_t           finishedId = 0;
        std::optional<OpenMicUtterance> finishedUtterance;
        std::uint64_t           discardedId = 0;
        std::uint64_t           nextUtterance = 0;
        std::string             lastNotice;
        std::chrono::steady_clock::time_point lastNoticeAt;
        // Listener thread only.
        SpeechSegmenter         segmenter;
        std::uint64_t           appliedGeneration = 0;
        std::chrono::steady_clock::time_point npcAudioUntil;
        std::thread             worker;
        // Written by the game thread, read by the listener thread.
        std::atomic<bool>       paused{true};
        std::atomic<bool>       streaming{false};
        std::atomic<std::uint64_t> transcribing{0};
        // Set by the game thread: an open mic take is in progress.
        std::atomic<bool>       takeBusy{false};
        std::atomic<int>        state{static_cast<int>(State::OFF)};
        std::atomic<bool>       running{false};
    };
}
