// Chat panel support that does not touch the game: chat command parsing and text
// validation, the render snapshot sent to the page, and ChatWorker, which submits one
// player line to the server and follows its turn until it settles.

#pragma once

#include "context.h"
#include "requests.h"
#include "features/voiceinput/VoiceInput.h"
#include "features/chat/NarrationDisplay.h"
#include "transport.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace chim {
    // Native-owned chat turn IDs are generated as "chat_" + 32 hex characters.
    // Every turn ID starting with "chat_" (including "chat_" itself) belongs to
    // the chat namespace: it is presented only in the chat panel that created
    // it and never falls back to the diagnostic HUD presentation.
    constexpr std::string_view CHAT_TURN_PREFIX = "chat_";
    // True for any turn ID in the chat namespace (it starts with CHAT_TURN_PREFIX).
    bool isChatTurn(std::string_view argTurnId);

    // Size limits shared with the chat page: command size, player text length and history length.
    constexpr std::size_t MAX_CHAT_COMMAND_BYTES = 4096;
    constexpr std::size_t MAX_CHAT_TEXT_CODE_POINTS = 500;
    constexpr std::size_t MAX_CHAT_LINES = 50;
    // JavaScript-safe integer bound for session tokens and revisions.
    constexpr std::uint64_t MAX_CHAT_TOKEN = 9007199254740991ULL;

    // 1-500 code points of valid UTF-8 without C0 controls or DEL (the
    // server's rule), and not only whitespace.
    bool validChatText(std::string_view argText);

    // The commands the chat page can send.
    enum class ChatAction {
        INVALID,
        SEND,
        CANCEL,
        CLOSE,
        OPEN_MENU, // close an idle panel and open the master menu; carries only the session
        SELECT_NARRATOR,
        REFRESH_NARRATORS,
        OPEN_MIC_ARM,
        OPEN_MIC_MUTE,
        OPEN_MIC_DISARM
    };

    // Existing commands carry session/text; Open Mic intents additionally require the native state generation.
    // Anything else (unknown members, oversized input, invalid text for send,
    // non-integer session) is INVALID. The caller checks the session.
    struct ChatCommand {
        ChatAction    action = ChatAction::INVALID;
        std::uint64_t session = 0;
        std::string   text;
        std::string narratorId;
        std::uint64_t stateGeneration = 0; // AUTO commands only, native-minted state token
    };
    // Parses one page command; anything malformed is returned as INVALID.
    ChatCommand parseChatCommand(std::string_view argJson);

    // One line of the chat history shown in the panel.
    struct ChatLine {
        std::uint64_t id = 0;
        bool          npc = false;
        std::string   speaker;
        std::string   text;
        std::vector<DisplaySegment> segments;
        bool fromVoice = false; // voice acceptance must never clear a typed draft
    };

    struct OpenMicView {
        bool permitted = false;
        bool configured = false;
        bool armed = false;
        bool muted = true;
        bool canArm = false;
        bool captureAutomatic = false;
        std::uint64_t generation = 1;
        double threshold = 0;
        std::uint32_t endDelayMs = 0;
        std::uint32_t muteKey = 0;
        std::string state = "off";
        std::string reason = "disabled";
        // Avoid repeated unchanged snapshots while the armed watcher checks native fences.
        bool sameState(const OpenMicView& other) const {
            return permitted == other.permitted && configured == other.configured && armed == other.armed
                && muted == other.muted && canArm == other.canArm && captureAutomatic == other.captureAutomatic
                && generation == other.generation && threshold == other.threshold && endDelayMs == other.endDelayMs
                && muteKey == other.muteKey && state == other.state && reason == other.reason;
        }
    };

    // Complete snapshot sent to window.chim4ChatRender. status is one of
    // idle, sending, cancelling, cancelled, error.
    struct ChatView {
        std::uint64_t        session = 0;
        std::uint64_t        revision = 0;
        bool                 visible = false;
        bool                 hasTarget = false;
        std::uint32_t        targetRid = 0;
        std::string          targetName;
        std::string          status = "idle";
        std::string          message;
        std::deque<ChatLine> lines;
        bool                 canSend = false;
        bool                 canCancel = false;
        bool                 canOpenMenu = false; // the master menu exists and the panel owns no turn or speech
        VoiceInputView       voiceInput;
        OpenMicView          openMic;
        std::optional<NarratorTarget> narrator;
        bool narratorSelector = false;
        std::vector<std::pair<NarratorTarget, std::string>> narrators;
    };
    // Serializes the snapshot as the JSON the page's render function reads.
    std::string renderChatJson(const ChatView& argView);

    // One chat submission. Every fence comes from one native context snapshot.
    struct ChatSubmission {
        std::string     turnId;
        ContextSnapshot context;
        std::uint32_t   targetRid = 0;
        std::string     text;
        bool            progressiveVoice = false; // set by ChatWorker from its startup setting
        std::optional<NarratorTarget> narrator; // explicit actor-free branch; targetRid is not used or serialized
    };

    // Reported by the worker. ACCEPTED is sent once when the server created
    // (201) or confirmed (200) the turn; SETTLED is sent exactly once per
    // submission when the worker is idle again. outcome is one of:
    // presented, not_presented, spoken, not_spoken (voiced replies settle with
    // their speech delivery, not their presentation), failed, ended, timeout,
    // refused_rate, refused_stale, refused, unreachable, cancelled.
    struct ChatResult {
        enum class Stage {
            ACCEPTED,
            SETTLED
        };
        Stage         stage = Stage::SETTLED;
        std::string   turnId;
        std::uint64_t turnRevision = 0;
        std::string   outcome;
        std::string   detail;  // server error code or status, allowlisted characters only
    };

    // The single native chat worker. It owns at most one submission at a time
    // (no queue): POST /api/v1/dialogue/request, then bounded status polling
    // (at most twice per second, only while the turn is live), and a
    // best-effort POST /api/v1/dialogue/cancel with the original fences when
    // the submission is cancelled locally or its outcome is unknown. One turn
    // deadline (the server's maximum 180 s TTL) starts before the first POST; returned
    // expires_in_ms values can only shorten it. Every acknowledgement and status
    // must match the submission's identity, fences, target, text and revision,
    // or it is ignored. Transient POST failures retry the same bytes, but never
    // after a local cancellation. A cancelled submission is kept until its
    // cancellation was attempted, so a new one cannot start before the old one
    // settled. Every HTTP exchange is bounded and none runs under the worker
    // lock. argNotify runs on the worker thread, must not block and is never
    // called with the worker lock held.
    class ChatWorker {
    public:
        // Stores the settings and the result callback; nothing runs until start().
        ChatWorker(std::string argApiBase, Log& argLog, std::function<void(const ChatResult&)> argNotify);
        // Stops and joins the worker.
        ~ChatWorker();

        ChatWorker(const ChatWorker&) = delete;
        ChatWorker& operator=(const ChatWorker&) = delete;

        // Before start: request S40 segmented speech instead of the legacy single-file reply.
        void setProgressiveVoice(bool argEnabled) { memberProgressiveVoice = argEnabled; }

        // Before start: process-lifetime adapter for the existing game-thread presentation task boundary.
        void setNarratorPresenter(DialogueSource* argPresenter) { memberNarratorPresenter = argPresenter; }

        // Uses the same bounded worker slot as turns; a response is correlated with its original UI session/context.
        bool requestNarrators(ContextSnapshot argContext, std::uint64_t argSession,
            std::function<void(ContextSnapshot, std::uint64_t, std::vector<std::pair<NarratorTarget, std::string>>, std::string)> argNotify);

        // Starts the worker; false, with a log line, when the thread cannot be created.
        bool start();
        // Bounded by the HTTP exchange in progress. Not under the loader lock.
        void stop();

        // False when a submission is still in progress or the worker is not running.
        bool submit(ChatSubmission argSubmission);
        // Permanently suppresses the submission with this turn ID (if it is the
        // current one) and schedules its server cancellation. Never waits.
        void cancel(const std::string& argTurnId);

    private:
        struct CatalogJob {
            ContextSnapshot context;
            std::uint64_t session = 0;
            std::function<void(ContextSnapshot, std::uint64_t, std::vector<std::pair<NarratorTarget, std::string>>, std::string)> notify;
        };
        // Worker-only catalog fetch; no game/Prisma calls or provider access.
        void fetchNarrators(const CatalogJob& argJob);
        std::optional<CatalogJob> memberCatalog;
        DialogueSource* memberNarratorPresenter = nullptr;
        bool memberProgressiveVoice = false; // immutable once started
        struct Job {
            ChatSubmission submission;
            bool           cancelled = false;
        };

        // Worker-thread bookkeeping of one process() call, read by run() after an exception.
        struct Progress {
            bool posted = false;   // a creation POST was sent (the turn may exist)
            bool settled = false;  // the job was released and its result reported
        };

        // Worker loop: takes the current submission and follows it until it settles.
        void run();
        // Submits one chat turn and polls it until it settles; argProgress tells run() how far it got if it throws.
        void process(const ChatSubmission& argSubmission, Progress& argProgress);
        // True when the worker is stopping or this job was cancelled locally.
        bool cancelled(const std::string& argTurnId);
        // True only when this job was cancelled locally.
        bool cancelRequested(const std::string& argTurnId);
        // Waits up to argWait; true when the job was cancelled or the worker is stopping.
        bool waitCancelled(const std::string& argTurnId, std::chrono::milliseconds argWait);
        // Waits up to argWait; true when the worker is stopping.
        bool waitStopping(std::chrono::milliseconds argWait);
        // Posts a bounded, best-effort cancellation of the original submission.
        void sendCancel(const ChatSubmission& argSubmission);
        // Passes a result to the owner, logging any exception instead of passing it on.
        void notify(ChatResult argResult);
        // Worker thread, after run() ended with an exception: closes submit() and
        // settles the submission the worker still owned, once.
        void abandonAfterAbort() noexcept;

        std::string                            memberApiBase;
        Log&                                   memberLog;
        std::function<void(const ChatResult&)> memberNotify;
        std::mutex                             memberMutex;
        std::condition_variable                memberCv;
        std::optional<Job>                     memberJob;
        std::atomic<bool>                      memberStopping{ false };
        std::thread                            memberWorker;
    };
}
