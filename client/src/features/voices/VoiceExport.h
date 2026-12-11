// Voice export: sends one voice sample for every voice type in the load order to the server, which
// keeps it as a WAV file so TTS providers that clone voices from a sample (PocketTTS/audio.cpp) can
// speak with the game's own voices. Migrated from the previous CHIM plugin's sendAllVoices
// (Plugin/Papyrus.cpp), and started from the Utilities window.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // Single shared export. Every public method runs on the game thread; the folder scan runs on a
    // short-lived thread of its own and the uploads on the ApiClient worker, and both hand their
    // results back to the game thread, so the export's state is only ever touched there.
    class VoiceExport {
    public:
        static constexpr auto UPLOAD_PATH = "/api/v1/tts/voice-sample";
        // The server refuses larger files; Skyrim's longest voice lines are far below it.
        static constexpr std::size_t MAX_SAMPLE_BYTES = 4194304;

        // What the Utilities window shows. Counts cover the current or last export.
        struct Progress {
            bool        running = false;
            // Voice types with a sample to send.
            std::size_t total = 0;
            std::size_t stored = 0;
            std::size_t failed = 0;
            // Voice types for which no sample was found (their dialogue is only in archives).
            std::size_t missing = 0;
            std::string message;
        };

        // Called on the game thread each time the progress changes.
        using ProgressHandler = std::function<void(const Progress&)>;

        // Returns the shared export.
        static VoiceExport& get();

        // Sets who hears about progress (the Utilities window). Call once, before start().
        void setProgressHandler(ProgressHandler argHandler);

        // Starts an export unless one is running. Returns false, and reports why, when it cannot start.
        void start();

        // Stops sending after the sample that is on its way; samples already stored stay on the server.
        void stop();

        // Returns the latest progress, such as for a window that just opened.
        const Progress& getProgress() const { return progress; }

    private:
        // A voice type and the game file that will be sent as its sample.
        struct Candidate {
            std::string voiceId;
            // Below Data/, as the game's file system names it: Sound\Voice\Skyrim.esm\FemaleNord\x.fuz
            std::string resourcePath;
        };

        // A voice type still to be matched with a loose file, found on the game thread.
        struct VoiceTypeFolder {
            std::string voiceId;
            std::string pluginName;
            std::string editorId;
        };

        VoiceExport() = default;

        // Game thread: lists the loaded voice types, takes the bundled sample where there is one,
        // and leaves the others to the folder scan.
        void collectVoiceTypes(std::vector<Candidate>& argCandidates, std::vector<VoiceTypeFolder>& argFolders) const;

        // Any thread: returns the largest .fuz, .xwm or .wav below Data/Sound/Voice/<plugin>/<editor ID>
        // for each voice type, as a resource path; voice types without loose files are left out.
        static std::vector<Candidate> findLooseSamples(const std::vector<VoiceTypeFolder>& argFolders);

        // Any thread: the largest voice file of one voice type's folder, or nothing when it has none.
        static std::optional<Candidate> findLargestFile(const VoiceTypeFolder& argFolder);

        // Game thread: the folder scan finished; the uploads begin.
        void onCandidatesReady(std::uint64_t argRunId, std::vector<Candidate> argCandidates, std::size_t argMissing);

        // Game thread: reads the next sample and queues its upload, or ends the export when none is left.
        void sendNext();

        // Game thread: one upload finished; counts it and continues with the next sample.
        void onUploaded(std::uint64_t argRunId, const std::string& argVoiceId, int argStatus, bool argConnected, const std::string& argError);

        // Game thread: marks the export finished, tells the window and shows a notification.
        void finish(const std::string& argMessage);

        // Game thread: passes the progress to the handler.
        void report();

        ProgressHandler       onProgress;
        Progress              progress;
        std::deque<Candidate> queue;
        // Changes with every start and stop, so late results of an older export are ignored.
        std::uint64_t         runId = 0;
        bool                  stopRequested = false;
    };
}
