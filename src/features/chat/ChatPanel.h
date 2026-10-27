// The PrismaUI chat panel inside the game: one hidden view (CHIM4/chat.html) that the
// chat key opens for the exact actor under the crosshair. It owns the panel state, the
// Prisma view and focus, the chat key, the page's commands and the chat worker's results,
// and shows a chat reply only in the panel session that owns its turn. One instance is
// created at plugin load and never destroyed.

#pragma once

#include "chat.h"
#include "context.h"
#include "core/PluginConfig.h"
#include "features/voiceinput/OpenMicSession.h"
#include "features/chat/RecentConversation.h"
#include "features/status/StatusModel.h"
#include "features/voice/GameVoice.h"
#include "features/voice/VoiceTurnOwner.h"
#include "requests.h"
#include "skyrim/ChatTurnPresenter.h"
#include "skyrim/GameState.h"
#include "transport.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <variant>

namespace PRISMA_UI_API {
    class IVPrismaUI1;
}

namespace chim {
    class StatusBar;

    // The page sends JSON commands through window.chim4ChatCommand and receives complete
    // snapshots through window.chim4ChatRender; it never supplies a target, rid or fence.
    // Every engine and Prisma call runs on the game thread; Prisma callbacks and worker
    // results only copy bounded data and schedule game-thread tasks. memberMutex guards
    // memberChat and is never held across a Prisma or HTTP call. A chat reply is shown only
    // by present(), after the existing fence, target and claimPresentation checks.
    //
    // PrismaUI's callbacks are plain function pointers with no user data, so the static
    // callbacks reach the one instance through a private pointer that the constructor sets
    // once, at plugin load before any of them is registered. GameEvents forwards context
    // changes to onContextChanged().
    class ChatPanel final : public ChatTurnPresenter, public VoiceTurnOwner {
    public:
        // Startup-only, immutable before views are created; no new command or settings writer.
        void configureAppearance(const PluginConfig& argConfig) { memberAppearance = argConfig.appearanceJson(); }

        // Keeps references to the process-lifetime load state, context, game voice and log.
        // argRunDeferred applies all game-thread work whose own task could not be queued
        // (the plugin's recovery step); the chat key and page commands call it first.
        ChatPanel(GameState& argGameState, GameContext& argContext, GameVoice& argVoice, Log& argLog, void (*argRunDeferred)());

        // One instance owns the panel, the view and the static callback pointer.
        ChatPanel(const ChatPanel&) = delete;
        ChatPanel& operator=(const ChatPanel&) = delete;

        // Plugin load: the running chat worker, or null when chat requests are unavailable.
        // Set once, after the worker started and before the game can open the panel.
        void setWorker(ChatWorker* argWorker) { memberWorker = argWorker; }

        // Plugin load: optional process-lifetime PTT owner and startup-only effective key.
        void setVoiceInput(VoiceInput* argInput, std::uint32_t argKey) { memberVoiceInput = argInput; memberVoiceKey = argKey; }

        // Startup permission/tuning is separate from a runtime arm, which is always initially off.
        void configureOpenMic(const PluginConfig& argConfig) {
            memberOpenMic.configure(argConfig.openMicEnabled, argConfig.openMicThreshold, argConfig.openMicEndDelayMs);
            memberOpenMicMuteKey = argConfig.openMicMuteBinding.effective;
        }

        // Worker thread: queue one bounded game-thread focus/fence/result check, never engine calls here.
        bool onVoicePulse();

        // Game thread recovery for a queue failure; never waits for audio or HTTP.
        void applyDeferredVoice();

        // Plugin load: the status bar told about every rendered panel state. Set once,
        // before the game can open the panel.
        void setStatusBar(StatusBar* argStatusBar) { memberStatusBar = argStatusBar; }

        // Game thread, at DataLoaded: registers the chat key and creates the hidden view.
        // PrismaUI is optional: without it the chat key only shows a short notice.
        void init(std::uint32_t argToggleKey);

        // Game thread: closes the panel when its context changed, the game is no
        // longer ready or a blocking menu is open.
        void checkContext();

        // Game thread: closes the panel when a blocking menu opens.
        void onMenu(std::string_view argMenu, bool argOpening);

        // Any thread (GameContext listener): queues at most one context check.
        void onContextChanged();

        // Game thread, from the master menu: opens a closed panel for the actor under the
        // crosshair, like the chat key, but only while the context is still exactly
        // argContextRevision. It never closes an open panel.
        void requestOpen(std::uint64_t argContextRevision);

        // Existing master-menu action opens the actor-independent selector; no new hotkey or provider call.
        void requestNarrators(std::uint64_t argContextRevision);

        // Game thread, at DataLoaded: the master menu registers how the panel's Menu button opens it,
        // only after its own view exists. argOpener runs in a later game-thread task, after the panel
        // closed, with the context revision and load generation the panel was opened in.
        void setMenuOpener(void (*argOpener)(std::uint64_t, std::uint32_t)) { memberMenuOpener = argOpener; }

        // Game thread: explicit narrator ownership/presentation; the actor-based interface remains unchanged.
        bool ownsNarratorTurn(const std::string& argTurnId, const NarratorTarget& argTarget) override;
        PresentOutcome presentNarrator(const TurnFences& argFences, const NarratorTarget& argTarget,
            const std::string& argSpeaker, const std::string& argText) override;

        // Any thread: true while a chat panel session is open.
        [[nodiscard]] bool isOpen() const { return memberOpen.load(); }

        // True when a running chat worker was set at plugin load.
        [[nodiscard]] bool hasWorker() const { return memberWorker != nullptr; }

        // Game thread: the lines the latest closed panel session showed, when that session
        // belongs to the current game instance and load; otherwise empty.
        RecentSnapshot recentConversation();

        // Chat worker thread: applies one result to the owning session only.
        void onWorkerResult(const ChatResult& argResult);

        // The plugin's recovery step (game thread) calls the next three in this order, with the
        // voice endings between the DOM-ready and the context check, as their tasks would have run.

        // Game thread: marks the page ready whose DOM-ready task could not be queued.
        void applyDeferredDomReady();

        // Game thread: runs the context check whose task could not be queued.
        void applyDeferredCheck();

        // Game thread: sends the snapshot whose render task (or dropped command) left it owed.
        void applyDeferredRender();

        // True while the open panel owns this exact turn for this target.
        bool ownsTurn(const std::string& argTurnId, std::uint32_t argRid) override;

        // Game thread: shows the reply only in the panel session that owns this exact turn
        // and target, and only after the presentation claim succeeds.
        PresentOutcome present(const TurnFences& argFences, std::uint32_t argRid, const std::string& argSpeaker, const std::string& argText,
            bool argVoiced, bool argContinuation = false, const std::vector<DisplaySegment>& argSegments = {}) override;

        // True while the open panel owns this exact turn and target and that turn is
        // the one being spoken, so a voice may keep playing.
        bool ownsVoice(const std::string& argTurnId, std::uint32_t argRid) override;

        // Game thread: playback of the owned voiced reply was observed.
        void voiceStarted(const std::string& argTurnId) override;

        // Game thread: the voice of argTurnId settled; only the owning panel session is updated.
        void voiceEnded(const std::string& argTurnId, VoiceEnding argEnding, const std::string& argReason) override;

    private:
        std::string memberAppearance; // Copied bounded startup metadata; read on the game thread only.
        // Toggles the chat panel on the configured key.
        class KeySink final : public RE::BSTEventSink<RE::InputEvent*> {
        public:
            // Keeps a reference to the panel that owns this sink.
            explicit KeySink(ChatPanel& argOwner) : memberOwner(argOwner) {}

            // Game thread: toggles the panel on a key-down of the chat key and ignores all other input.
            RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* argEvent, RE::BSTEventSource<RE::InputEvent*>*) override;

        private:
            ChatPanel& memberOwner;
        };

        // The panel session and the turns it owns. Guarded by memberMutex.
        struct ChatState {
            std::uint64_t        session = 0;  // 0 while closed
            std::uint64_t        revision = 0;
            std::uint64_t        contextRevision = 0;  // the context the panel was opened in
            RecentFence          fence;                // the game and load the panel was opened in
            std::uint32_t        rid = 0;
            ReferenceProvenance  provenance;
            bool narratorSelector = false;
            std::optional<NarratorTarget> narrator;
            std::vector<std::pair<NarratorTarget, std::string>> narrators;
            std::string          name;
            std::string          playerName;
            std::string          status = "idle";
            std::string          message;
            std::deque<ChatLine> lines;  // at most chim::MAX_CHAT_LINES
            bool                 linesDropped = false;  // older lines of this session were dropped
            std::uint64_t        nextLine = 1;
            // The single live turn this panel owns; presentation requires an exact match.
            std::string          activeTurn;
            std::string          activeText;
            bool                 activeFromVoice = false;
            std::uint64_t        activeRevision = 0;  // 0 until the server accepted it
            std::string          cancellingTurn;      // cancelled in this session, not yet settled
            std::string          workerTurn;          // still held by the worker, from any session
            // The owned turn whose reply text is shown and is now being spoken. It
            // keeps activeTurn (Cancel, no Send) until the local playback settled.
            std::string          voiceTurn;
            bool                 voiceSpeaking = false;  // playback of voiceTurn was observed
            std::uint64_t roleLineId = 0; // Only the current turn may grow this one existing transcript row.
            std::string roleSpeaker;
        };

        // Prisma thread: the page of argView finished loading.
        static void domReadyCallback(std::uint64_t argView);

        // Prisma listener thread: one command from the page.
        static void commandCallback(const char* argArgument);

        // Appends a display-safe line to the panel history. The caller holds memberMutex.
        static void addLine(ChatState& argState, bool argNpc, const std::string& argSpeaker, const std::string& argText, bool argFromVoice = false);

        // Game thread: a user-facing reason why argActor cannot be the chat target, or nullptr.
        static const char* targetFailure(RE::Actor* argActor, ReferenceProvenance& argProvenance);

        // Game thread: sends one complete snapshot to the page.
        void render();

        // Any thread: queues at most one render task.
        void requestRender();

        // Game thread: releases only the focus this plugin took and hides the view.
        void releaseFocus();

        // Game thread: the current game instance and load generation.
        RecentFence currentFence() const;

        // Game thread: invalidates the session and cancels its owned turn.
        void close(const char* argReason);

        // Game thread: opens the panel for the actor under the crosshair.
        void openPanel(bool argNarratorSelector = false);

        // Native-held catalog rows are selected by UUID only after session-correlated validation.
        void refreshNarrators();
        void selectNarrator(const std::string& argId);

        // Shared text presentation keeps one claim/session path for a closed physical-or-narrator target type.
        PresentOutcome presentOwned(const TurnFences& argFences, const std::variant<std::uint32_t, NarratorTarget>& argTarget,
            const std::string& argSpeaker, const std::string& argText, bool argVoiced, bool argContinuation,
            const std::vector<DisplaySegment>& argSegments);

        // Game thread, from the chat key: closes an open panel or opens a closed one.
        void toggle();

        // Game thread: sets an error status that keeps the panel and the draft.
        void refuse(const char* argMessage);

        // Game thread: sends the player's text for the panel's target.
        bool send(const std::string& argText, bool argFromVoice = false);

        // Game thread: cancels the panel's live turn at once.
        void cancel();

        // Game thread: closes an idle, current panel and queues one master menu opening.
        void openMasterMenu();

        // Game thread: true while the panel owns no turn, playback or voice capture, so closing it
        // for the menu cannot cancel anything the player started.
        bool idleForMenu();

        // Game thread: one copied UI command.
        void applyCommand(const std::string& argJson);

        // Prisma listener thread: copies one bounded command and queues it.
        void onCommand(const char* argArgument);

        // Game thread: marks the current view ready, once.
        void domReady(std::uint64_t argView);

        // Prisma thread: queues domReady(), or keeps the view for the recovery step.
        void onDomReady(std::uint64_t argView);

        // Game thread: preserves the owned key-up even when focus/menu changed after key-down.
        void voiceKey(bool argDown);

        // Game thread: revalidates the frozen actor/session/load and consumes a transcript once.
        void checkVoiceInput();

        // Game thread: invalidate generation before signalling device/server cleanup.
        void cancelVoiceInput();

        // Game thread: foreground process and this exact Prisma view must own interaction.
        bool voiceFocus() const;

        struct VoiceTarget {
            TranscriptionRequest request;
            ReferenceProvenance provenance;
        };
        // Game thread: one current stored panel target, never a new crosshair/listener inference.
        std::optional<VoiceTarget> panelVoiceTarget(VoiceInputMode argMode);
        // Game thread: revalidate physical target and session, optionally its exact capture generation.
        bool voiceTargetCurrent(const VoiceTarget& argTarget, bool argCapture);
        // Game thread: the panel owns no accepted, cancelling, worker or playback turn.
        bool voiceIdle();
        // Game thread: fresh capture admission, including a held manual intent after old AUTO cleanup.
        bool beginVoiceTarget(VoiceTarget argTarget);
        // Game thread: AUTO-only cancellation cannot reset manual ownership or its held intent.
        void cancelAutomaticInput();
        // Game thread: invalidate the arm and close its automatic input; accepted chat stays independent.
        void disarmOpenMic(const char* argReason);
        // Game thread: explicit state-token commands, with no preference/provider/target fields from the page.
        void openMicCommand(ChatAction argAction, std::uint64_t argExpected);
        // Game thread: bounded resume after quiet output, while the original arm remains valid.
        void stepOpenMic();
        // Game thread: closed, bounded status for the local controls; no microphone data or endpoint.
        OpenMicView openMicView();
        OpenMicSession memberOpenMic;
        OpenMicView memberRenderedOpenMic;
        std::optional<VoiceTarget> memberAutoTarget;
        std::optional<VoiceTarget> memberPendingManual;
        std::chrono::steady_clock::time_point memberManualDeadline;
        std::uint32_t memberOpenMicMuteKey = 0;
        std::string memberOpenMicReason;
        VoiceInputView memberRenderedVoice;
        VoiceInput* memberVoiceInput = nullptr;
        std::uint32_t memberVoiceKey = 0;
        std::uint64_t memberCaptureGeneration = 0;
        bool memberVoiceHeld = false;
        // Game thread: the held latch outlived a cancelled capture, so its key-up may have been lost.
        // Only the next key-up clears it; a key-down meanwhile is refused instead of starting capture.
        bool memberVoiceStale = false;
        bool memberVoiceStaleNotified = false;  // the release guidance was shown once for this stale hold
        std::optional<VoiceTarget> memberVoiceTarget;
        std::atomic<bool> memberVoiceCheckQueued{false};
        std::atomic<bool> memberVoiceCheckOwed{false};

        static ChatPanel* memberInstance;  // set once at plugin load, never cleared

        GameState&   memberGameState;
        GameContext& memberContext;
        GameVoice&   memberVoice;
        Log&         memberLog;
        void         (*memberRunDeferred)();
        ChatWorker*  memberWorker = nullptr;  // set once at plugin load; null without a running worker
        StatusBar*   memberStatusBar = nullptr;  // set once at plugin load; null without a status bar
        void         (*memberMenuOpener)(std::uint64_t, std::uint32_t) = nullptr;  // game thread; null without a menu view
        KeySink      memberKeySink{ *this };

        std::mutex                  memberMutex;
        ChatState                   memberChat;  // guarded by memberMutex
        RecentConversation          memberRecent;  // game thread only
        PRISMA_UI_API::IVPrismaUI1* memberPrisma = nullptr;  // set once at DataLoaded on the game thread
        std::uint64_t               memberView = 0;          // PrismaView; game thread
        std::uint32_t               memberToggleKey = 0;     // set at DataLoaded before the key sink is registered
        bool                        memberDomReady = false;  // game thread
        bool                        memberFocused = false;   // game thread: this plugin holds focus for the view
        bool                        memberMissingLogged = false;
        std::uint64_t               memberSessionCounter = 0;  // game thread
        std::atomic<bool>           memberOpen{ false };
        std::atomic<bool>           memberRenderQueued{ false };
        std::atomic<bool>           memberCheckQueued{ false };
        std::atomic<int>            memberCommandsQueued{ 0 };
        // Set when the task for a render, a context check or the page's DOM-ready
        // could not be queued; the recovery step applies them later.
        std::atomic<bool>           memberRenderOwed{ false };
        std::atomic<bool>           memberCheckOwed{ false };
        std::atomic<std::uint64_t>  memberDomReadyDeferred{ 0 };  // the ready view, or 0
    };
}
