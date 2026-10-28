// Prisma Settings read and closed global narration edit for the master menu: the request for
// POST /api/v1/game/settings/read, the checked server answer reduced to a safe display
// DTO, and separate fixed read/write worker instances. Global settings are read without a
// person; with the target captured when the menu opened, the effective values of that
// character are read. It has no CommonLibSSE or game dependency, so it is part of
// chim_transport and can be checked outside Skyrim.

#pragma once

#include "features/npc/NpcDetails.h"
#include "requests.h"
#include "transport.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace chim {
    // One model connection as configured. label and model are absent when unset or when
    // the server withheld them; no endpoint, connection ID or credential is ever kept.
    struct SettingsConnection {
        std::string                state;   // assigned, unassigned or unavailable
        std::optional<std::string> label;
        std::optional<std::string> model;
        std::optional<std::string> reason;  // why it is unassigned or unavailable
    };

    // A dialogue slot or supporting role and where its value comes from.
    struct SettingsAssignment {
        std::string        name;    // slot or role key from the server's registry
        std::string        source;  // global, profile or character
        SettingsConnection connection;
    };

    // One background task. status planned means the assignment is stored only.
    struct SettingsTask {
        std::string                task;
        std::string                label;
        std::string                category;
        std::string                status;     // live or planned
        std::optional<std::string> note;
        std::string                selection;  // inherit, override or unassigned
        std::string                source;
        SettingsConnection         connection;
    };

    // The speech settings; numbers and language are absent when not set.
    struct SettingsSpeech {
        bool                       enabled = false;
        std::string                enabledSource;
        std::string                connectionSource;
        SettingsConnection         connection;
        std::optional<std::string> language;
        std::string                languageSource;
        std::optional<double>      speed;
        std::string                speedSource;
        std::optional<double>      temperature;
        std::string                temperatureSource;
        std::string                voiceState;
    };

    // The checked answer. targetStatus is none (global only), unknown (no saved character,
    // globals shown) or known. When settingsStatus is not resolved the lists are empty and
    // speech is absent.
    struct PrismaSettings {
        std::string                     targetStatus;
        bool                            hasPreset = false;
        std::uint64_t                   presetId = 0;
        std::optional<std::string>      presetLabel;
        std::string                     presetStatus;  // active or archived
        std::string                     settingsStatus;
        std::optional<std::string>      settingsScope;
        std::vector<SettingsAssignment> dialogueSlots;
        std::vector<SettingsAssignment> roles;
        std::vector<SettingsTask>       tasks;
        std::optional<SettingsSpeech>   speech;
        // Missing on an older server; never interpreted as Off. The setting is global-only.
        std::optional<std::string>      narrationMode;
        // Coherent global capability; revision never enters the JavaScript snapshot.
        std::optional<std::uint64_t>    narrationRevision;
        std::optional<std::string>      narrationSavedMode;
        // Immutable local configuration, supplied by the worker rather than trusted from server data.
        std::optional<bool>             progressiveVoice;
    };

    // Everything one request is fenced to. hasTarget false sends target null (global
    // settings only); requestGeneration is local and never sent.
    struct SettingsRequest {
        std::string         instanceId;
        std::string         clientId;
        std::uint64_t       contextRevision = 0;
        std::uint32_t       loadGeneration = 0;
        bool                hasTarget = false;
        std::uint32_t       rid = 0;
        ReferenceProvenance provenance;
        std::uint64_t       requestGeneration = 0;
        std::optional<std::string> narrationWriteMode;
        std::uint64_t expectedGlobalRevision = 0;
    };

    // The outcome of one request; states and reasons are NPC Details' (UNKNOWN is unused).
    struct SettingsResult {
        std::uint64_t                 requestGeneration = 0;
        NpcDetailsState               state = NpcDetailsState::UNAVAILABLE;
        std::string                   reason;
        std::optional<PrismaSettings> settings;
        std::optional<std::string> savedMode;
        std::uint64_t globalRevision = 0;
    };

    // What the menu page shows on its Settings subpage. scope says whether the newest
    // request named the session's target (npc) or asked for global settings only (global).
    struct SettingsPageView {
        NpcDetailsState               state = NpcDetailsState::IDLE;
        std::string                   reason;
        std::uint64_t                 request = 0;
        bool                          npcScope = false;
        std::uint64_t                 narrationSaveRequest = 0; // local write correlation, never a CAS revision
        std::string                   narrationSaveState = "idle"; // pending, saved, refresh_required
        std::optional<PrismaSettings> settings;
    };

    // Builds requests, checks answers and writes the page's view. Holds no state.
    class SettingsMessages {
    public:
        static constexpr auto        ROUTE = "/api/v1/game/settings/read";
        static constexpr auto        WRITE_ROUTE = "/api/v1/game/settings/inline-narration";
        static constexpr std::size_t MAX_WRITE_RESPONSE_BYTES = 4096;
        static constexpr auto        SCHEMA = "chim.prisma_settings/1";
        static constexpr std::size_t MAX_RESPONSE_BYTES = 65536;
        static constexpr std::size_t DIALOGUE_SLOTS = 4;
        static constexpr std::size_t MAX_ROLES = 8;
        static constexpr std::size_t MAX_TASKS = 16;
        // A connection label is at most 64 Unicode code points (the server's rule), so up to
        // 256 UTF-8 bytes; a task label is ASCII from the server's registry.
        static constexpr std::size_t MAX_LABEL_CODE_POINTS = 64;
        static constexpr std::size_t MAX_LABEL_BYTES = 256;
        static constexpr std::size_t MAX_TASK_LABEL_BYTES = 64;
        static constexpr std::size_t MAX_MODEL_BYTES = 128;
        static constexpr std::size_t MAX_NOTE_BYTES = 512;
        static constexpr std::size_t MAX_KEY_BYTES = 64;

        // The exact request body, or an empty string when any fence or target field is out
        // of range (the request is then not sent).
        static std::string requestBody(const SettingsRequest& argRequest);
        // The writer accepts three modes and emits only the six native-owned fields.
        static std::string writeBody(const SettingsRequest& argRequest);
        // A failed/uncertain exchange never grants a retry; only explicit Refresh does.
        static SettingsResult readWriteResponse(const SettingsRequest& argRequest, const NpcHttpResponse& argResponse);

        // Turns one HTTP exchange into a result for argRequest. A 200 answer must have the
        // schema, echo the request's context exactly, report a target status that fits the
        // request and keep every field within its enum and cap; otherwise it is UNAVAILABLE.
        static SettingsResult readResponse(const SettingsRequest& argRequest, const NpcHttpResponse& argResponse);
    };

    // Reads Settings or writes narration (fixed at construction) on one worker thread, exactly like
    // NpcDetailsWorker: submit() replaces a waiting request, cancel() drops results up to a
    // generation, one finished result is kept for the game thread, and the notifier must
    // only queue game-thread work. If the loop fails, the newest uncancelled request ends
    // as UNAVAILABLE client_error and later submits are refused.
    class SettingsWorker {
    public:
        using Fetch = std::function<NpcHttpResponse(const std::string& argBody)>;

        // Total time for one exchange, including connect.
        static constexpr auto REQUEST_TIMEOUT = std::chrono::milliseconds(4000);

        // Uses the configured API base through the shared bounded HTTP client.
        SettingsWorker(std::string argApiBase, Log& argLog, std::function<void()> argNotify, std::optional<bool> argProgressiveVoice = std::nullopt, bool argNarrationWrite = false);
        // Uses argFetch instead of HTTP (offline checks).
        SettingsWorker(Fetch argFetch, Log& argLog, std::function<void()> argNotify, std::optional<bool> argProgressiveVoice = std::nullopt, bool argNarrationWrite = false);
        // Stops and joins the worker; bounded by one exchange.
        ~SettingsWorker();

        SettingsWorker(const SettingsWorker&) = delete;
        SettingsWorker& operator=(const SettingsWorker&) = delete;

        // Starts the thread; false, with a log line, when it cannot be created.
        bool start();
        // Stops the thread and waits for the exchange in flight, if any.
        void stop();

        // Any thread: replaces the waiting request. False when the worker is not running,
        // was stopped or aborted, or the request is malformed (no result follows).
        bool submit(const SettingsRequest& argRequest);

        // Any thread: no result is kept for requests up to argGeneration.
        void cancel(std::uint64_t argGeneration);

        // Any thread: removes and returns the finished result, if any.
        std::optional<SettingsResult> takeResult();

    private:
        // Worker loop: waits for a request, exchanges it and keeps its result.
        void run();
        // Recovery after the worker loop ended with an exception (thread entry only).
        void abandonAfterAbort() noexcept;
        // Calls the owner's notifier; a failure is logged and never ends the worker.
        void notifyOwner(const char* argGeneration) noexcept;
        // One HTTP exchange through the bounded client (see json_http.h).
        NpcHttpResponse httpFetch(const std::string& argBody) const;

        std::string                    memberApiBase;
        Fetch                          memberFetch;
        Log&                           memberLog;
        std::function<void()>          memberNotify;
        const std::optional<bool>     memberProgressiveVoice;
        const bool                    memberNarrationWrite;
        std::mutex                     memberMutex;
        std::condition_variable        memberCv;
        bool                           memberStopping = false;   // guarded by memberMutex
        bool                           memberRunning = false;    // guarded by memberMutex
        std::optional<SettingsRequest> memberWaiting;            // guarded by memberMutex
        std::optional<std::uint64_t>   memberActiveGeneration;   // request in flight; guarded by memberMutex
        std::optional<SettingsResult>  memberResult;             // guarded by memberMutex
        std::uint64_t                  memberCancelledUpTo = 0;  // guarded by memberMutex
        std::thread                    memberThread;
    };
}
