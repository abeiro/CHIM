// The PrismaUI master menu inside the game: one hidden view (CHIM4/menu.html) that the
// chat panel's Menu button or an explicitly configured menu key opens. It shows the plugin version, a Chat button that hands over to the
// chat panel, the recent conversation the chat panel kept, the NPC Details and explicit Custom-only edits
// of the person under the crosshair when the menu opened, the read-only Settings
// (global, or effective for that person) and the read-only Conversation History with that
// person in the current load, one page at a time, the switch for the status bar and the switch
// and Refresh for the MiniHUD. It owns the menu session, its Prisma view and focus, the
// menu key, the native context, load and target identity checks, and the order in which
// page commands reach the feature workers. The page answers and their game-free
// conversions (worker requests, page cursors, the fitted snapshot) are the menu model in
// MenuMessages; the workers keep their own network rules. One instance is created at
// plugin load and never destroyed.

#pragma once

#include "context.h"
#include "core/PluginConfig.h"
#include "features/chat/ChatPanel.h"
#include "features/history/ConversationHistory.h"
#include "features/menu/MenuMessages.h"
#include "features/minihud/MiniHud.h"
#include "features/npc/NpcDetails.h"
#include "features/settings/PrismaSettings.h"
#include "features/status/StatusBar.h"
#include "skyrim/GameState.h"
#include "transport.h"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace PRISMA_UI_API {
    class IVPrismaUI1;
}

namespace chim {
    // The page sends JSON commands through window.chim4MenuCommand and receives complete
    // snapshots through window.chim4MenuRender; it never supplies a target, URL or actor.
    // The menu state is used only on the game thread, so it needs no lock; Prisma
    // callbacks and the context listener only copy bounded data, set atomics and schedule
    // game-thread tasks. The menu refuses to open over the chat panel or another focused
    // view, and the chat panel is opened only after the menu released its own focus.
    //
    // PrismaUI's callbacks are plain function pointers with no user data, so the static
    // callbacks reach the one instance through a private pointer that the constructor sets
    // once, at plugin load before any of them is registered.
    class MasterMenu final {
    public:
        // Startup-only, immutable before views are created; no new command or settings writer.
        void configureAppearance(const PluginConfig& argConfig) { memberAppearance = argConfig.appearanceJson(); }

        // Keeps references to the process-lifetime load state, context, chat panel, status bar,
        // MiniHUD and log.
        // argRunDeferred applies all game-thread work whose own task could not be queued
        // (the plugin's recovery step); the menu key and page commands call it first.
        MasterMenu(GameState& argGameState, GameContext& argContext, ChatPanel& argChatPanel, StatusBar& argStatusBar, MiniHud& argMiniHud, Log& argLog,
            void (*argRunDeferred)());

        // One instance owns the menu, the view and the static callback pointer.
        MasterMenu(const MasterMenu&) = delete;
        MasterMenu& operator=(const MasterMenu&) = delete;

        // Game thread, at DataLoaded: creates the hidden view, registers the key listener when the menu
        // or activation key is bound, and gives the chat panel its Menu button once the view exists.
        // The menu key is unbound by default; there is no fallback key. PrismaUI is optional: without
        // it a bound key only shows a short notice.
        void init(std::uint32_t argToggleKey);

        // Plugin load only: copy local binding metadata without retaining connection settings.
        void setControls(const PluginConfig& argConfig) {
            memberChatBinding = argConfig.chatBinding;
            memberMenuBinding = argConfig.menuBinding;
            memberVoiceBinding = argConfig.voiceBinding;
            memberManualActivationBinding = argConfig.manualActivationBinding;
        }

        // Plugin load only: process-lifetime dispatcher, configured independently of page/server messages.
        void setBrowserShortcut(BrowserShortcut* argBrowser) { memberBrowser = argBrowser; }

        // Worker thread: only marks an atomic and uses the existing game-task/recovery notification path.
        void onBrowserResult() { memberBrowserOwed = true; onDetailsResult(); }

        // Game thread: closes the menu when its context changed, the game is no longer
        // ready or a blocking menu is open.
        void checkContext();

        // Game thread: closes the menu when a blocking menu opens.
        void onMenu(std::string_view argMenu, bool argOpening);

        // Any thread (GameContext listener): queues at most one context check while open.
        void onContextChanged();

        // The plugin's recovery step (game thread) calls the next three.

        // Game thread: marks the page ready whose DOM-ready task could not be queued.
        void applyDeferredDomReady();

        // Game thread: runs the context check whose task could not be queued.
        void applyDeferredCheck();

        // Game thread: sends the snapshot a dropped command left owed, and applies an NPC
        // Details, Settings or History result whose task could not be queued.
        void applyDeferredRender();

        // Plugin load: the NPC Details worker, process lifetime. Without it the NPC Details
        // page shows that the details are unavailable.
        void setDetailsWorker(NpcDetailsWorker* argWorker) { memberDetailsWorker = argWorker; }

        // Independent Custom PATCH slots; no profile identity ever comes from the page.
        void setCustomWorker(NpcDetailsWorker* argWorker) { memberCustomWorker = argWorker; }

        // Independent read-only learned worker; notifier shares only game-thread scheduling.
        void setLearnedWorker(LearnedWorker* argWorker) { memberLearnedWorker = argWorker; }

        // Fixed read-only diary route; notifier shares only game-thread scheduling with Details.
        void setDiaryWorker(DiaryWorker* argWorker) { memberDiaryWorker = argWorker; }

        // Separate instance/slots and immutable activation route; notifier shares only game-thread scheduling.
        void setActivationWorker(NpcDetailsWorker* argWorker) { memberActivationWorker = argWorker; }

        // Any thread (the NPC Details worker): queues at most one task that takes its result.
        void onDetailsResult();

        // Plugin load: the Settings worker, process lifetime. Without it the Settings page
        // shows that the settings are unavailable.
        void setSettingsWorker(SettingsWorker* argWorker) { memberSettingsWorker = argWorker; }
        // Separate process-lifetime PATCH worker; revisions and context stay native-owned.
        void setNarrationWorker(SettingsWorker* argWorker) { memberNarrationWorker = argWorker; }

        // Any thread (the Settings worker): queues at most one task that takes its result.
        void onSettingsResult();

        // Plugin load: the History worker, process lifetime. Without it the History page
        // shows that the history is unavailable.
        void setHistoryWorker(HistoryWorker* argWorker) { memberHistoryWorker = argWorker; }

        // Any thread (the History worker): queues at most one task that takes its result.
        void onHistoryResult();

    private:
        std::string memberAppearance; // Copied bounded startup metadata; read on the game thread only.
        // Toggles the menu on the configured key.
        class KeySink final : public RE::BSTEventSink<RE::InputEvent*> {
        public:
            // Keeps a reference to the menu that owns this sink.
            explicit KeySink(MasterMenu& argOwner) : memberOwner(argOwner) {}

            // Game thread: toggles the menu on a key-down of the menu key and ignores all other input.
            RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* argEvent, RE::BSTEventSource<RE::InputEvent*>*) override;

        private:
            MasterMenu& memberOwner;
        };

        // Prisma thread: the page of argView finished loading.
        static void domReadyCallback(std::uint64_t argView);

        // Prisma listener thread: one command from the page.
        static void commandCallback(const char* argArgument);

        // Game thread, in the task the chat panel queued for its Menu button: forwards to the one instance.
        static void openFromChatCallback(std::uint64_t argContextRevision, std::uint32_t argLoadGeneration);

        // Game thread: opens the menu after the chat panel closed for it, only in the same context and load.
        void openFromChat(std::uint64_t argContextRevision, std::uint32_t argLoadGeneration);

        // Game thread: sends one complete snapshot to the page.
        void render();

        // Game thread: releases only the focus this plugin took and hides the view.
        void releaseFocus();

        // Game thread: ends the menu session and hides the view.
        void close(const char* argReason);

        // Game thread: the message and Chat availability for the current state.
        void describeChat(const ContextSnapshot& argContext);

        // Game thread: captures one target and opens either the main page or its read-only activation status.
        void openMenu(bool argActivation = false);

        // Game thread, from the menu key: closes an open menu or opens a closed one.
        void toggle();

        // Game thread: closes the menu and asks the chat panel to open, if the menu's
        // context is still current.
        void openChat(bool argNarrators = false);

        // Game thread: a menu session is open and argContext is still the context and load it
        // was opened in. Requests check this on a fresh snapshot before they reach a worker.
        bool contextMatches(const ContextSnapshot& argContext) const;

        // Game thread: a menu session is open and its context and load are still current.
        // A worker result is shown only while this holds.
        bool sessionCurrent() const;

        // Game thread: asks the browser shortcut to open the native-owned editor page for this session.
        void requestBrowser(const MenuCommand& argCommand);

        // Game thread: records the browser shortcut's outcome when it answers this session's newest request.
        void applyBrowserResult();

        // Game thread, at opening: the person under the crosshair and their provenance,
        // captured before the menu takes focus and kept for the whole session.
        static NpcTarget captureTarget();

        // Game thread: starts one NPC Details request for the session's target, fenced to
        // the menu's context; any earlier request of the session is cancelled.
        void requestDetails();

        // Game thread: shows the worker's result only when it answers the newest request of
        // this session in the same context.
        void applyDetailsResult();

        // Game thread: starts one Settings request fenced to the menu's context, for the
        // session's target when it can be identified and for global settings otherwise.
        // The NPC Details answer is cleared, so one snapshot carries at most one answer.
        void requestSettings();

        // Game thread: shows the Settings worker's result under the same rules as
        // applyDetailsResult().
        void applySettingsResult();
        // Save one global key for the current Settings view, without resolving an actor.
        void requestNarration(const MenuCommand& argCommand);
        // Publish only into the originating view; uncertainty requires explicit Refresh.
        void applyNarrationResult();

        // Game thread: starts one History request for the session's target, fenced to the
        // menu's context. argAction picks the cursor: newest (none), older (the shown page's
        // older cursor, refused without one) or retry (the last request's cursor). The other
        // features' answers are cleared, so one snapshot carries at most one answer.
        void requestHistory(MenuAction argAction);

        // Game thread: shows the History worker's result under the same rules as
        // applyDetailsResult().
        void applyHistoryResult();

        // Current-load only; paging tokens and revisions are held by native, never supplied by the page.
        void requestDiary(MenuAction argAction);
        // Parent Details remains retained; the command must match its current view token.
        void requestLearned(const MenuCommand& argCommand);
        // Suppress old-parent, target, context, load and session replies.
        void applyLearnedResult();
        // Cancel result publication without touching entries, recall or the parent Details draft.
        void clearLearnedAnswer();
        // Suppress replies for closed/replaced views or changed physical/context identity.
        void applyDiaryResult();
        // Cancel the old result slot when leaving this one read-only page.
        void clearDiaryAnswer();

        // Game thread: clears the History answer and cancels its request; the cursor returns
        // to the newest page.
        void clearHistoryAnswer();

        // Game thread: clears the NPC Details answer and cancels its request; the target stays.
        void clearDetailsAnswer();

        // Explicit Custom save for the exact details view; result is fenced to that same view.
        // An accepted request is recorded as a save with an unknown outcome until server evidence settles it.
        void requestCustom(const MenuCommand& argCommand);
        // Settles the record through the stored request generation first, then shows only the current view's result.
        void applyCustomResult();

        // Resolve the captured selection again on the game thread without reading or changing the crosshair.
        bool activationTargetCurrent() const;
        // Inspect status or explicitly save one preference using the native-held latest revision.
        void requestActivation(std::optional<std::string> argPreference = std::nullopt);
        // Consume only the activation instance's result for the newest request of this open session.
        void applyActivationResult();

        // Game thread: clears the Settings answer and cancels its request.
        void clearSettingsAnswer();

        // Game thread: one copied page command.
        void applyCommand(const std::string& argJson);

        // Prisma listener thread: copies one bounded command and queues it.
        void onCommand(const char* argArgument);

        // Game thread: marks the current view ready, once.
        void domReady(std::uint64_t argView);

        // Prisma thread: queues domReady(), or keeps the view for the recovery step.
        void onDomReady(std::uint64_t argView);

        static MasterMenu* memberInstance;  // set once at plugin load, never cleared

        ControlBinding memberChatBinding{66, 66};
        ControlBinding memberMenuBinding{0, 0, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};
        ControlBinding memberVoiceBinding{0, 0, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};
        ControlBinding memberManualActivationBinding{0, 0, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};
        bool memberActivationEntry = false; // fixed for one menu session
        GameState&   memberGameState;
        GameContext& memberContext;
        ChatPanel&   memberChatPanel;
        StatusBar&   memberStatusBar;
        MiniHud&     memberMiniHud;
        Log&         memberLog;
        BrowserShortcut* memberBrowser = nullptr; // process lifetime, never joined from game/DLL teardown
        std::uint64_t memberBrowserGeneration = 0;
        std::string memberBrowserOutcome;
        std::atomic<bool> memberBrowserOwed{ false };
        void         (*memberRunDeferred)();
        KeySink      memberKeySink{ *this };

        // Game thread only.
        PRISMA_UI_API::IVPrismaUI1* memberPrisma = nullptr;  // set once at DataLoaded
        std::uint64_t               memberView = 0;          // PrismaView
        std::uint32_t               memberToggleKey = 0;     // set at DataLoaded before the key sink is registered
        bool                        memberDomReady = false;
        bool                        memberFocused = false;   // this plugin holds focus for the view
        bool                        memberMissingLogged = false;
        std::string                 memberVersion;
        std::uint64_t               memberSessionCounter = 0;
        std::uint64_t               memberSession = 0;  // 0 while closed
        std::uint64_t               memberRevision = 0;
        std::uint64_t               memberContextRevision = 0;  // the context the menu was opened in
        std::uint32_t               memberLoadGeneration = 0;   // the load the menu was opened in
        std::string                 memberMessage;
        bool                        memberCanOpenChat = false;
        RecentSnapshot              memberRecent;  // captured at opening, cleared at closing
        // The only copy of the page answers; npc.target is captured at opening, and every
        // answer is cleared at opening and closing.
        MenuPages                   memberPages;
        std::uint64_t               memberDetailsGeneration = 0;  // never reset, so answers of older sessions never match
        NpcDetailsWorker*           memberDetailsWorker = nullptr;  // set at plugin load
        std::uint64_t              memberActivationGeneration = 0;
        std::uint64_t             memberCustomGeneration = 0;
        std::uint64_t             memberCustomDetailsRequest = 0;
        NpcDetailsWorker*          memberCustomWorker = nullptr;
        // Kept for the whole process; close, reopen, Reload and context changes never clear it.
        NpcCustomUncertainty       memberCustomUncertainty;
        std::uint64_t              memberDetailsScopeRequest = 0;  // the Details request memberDetailsScope belongs to, or 0
        NpcCustomScope             memberDetailsScope;             // its server scope; character ID set by its ready answer
        NpcDetailsWorker*          memberActivationWorker = nullptr;  // independent instance, process lifetime
        std::uint64_t               memberSettingsGeneration = 0;    // never reset, like memberDetailsGeneration
        SettingsWorker*             memberNarrationWorker = nullptr;
        std::uint64_t               memberNarrationGeneration = 0;
        std::uint64_t               memberNarrationView = 0;
        SettingsWorker*             memberSettingsWorker = nullptr;  // set at plugin load
        std::uint64_t              memberLearnedGeneration = 0;
        LearnedWorker*             memberLearnedWorker = nullptr;
        std::uint64_t              memberDiaryGeneration = 0;
        DiaryWorker*               memberDiaryWorker = nullptr;
        std::uint64_t               memberHistoryGeneration = 0;     // never reset, like memberDetailsGeneration
        HistoryWorker*              memberHistoryWorker = nullptr;   // set at plugin load

        // Any thread.
        std::atomic<bool>          memberOpen{ false };
        std::atomic<bool>          memberCheckQueued{ false };
        std::atomic<int>           memberCommandsQueued{ 0 };
        // Set when the task for a render, a context check or the page's DOM-ready
        // could not be queued; the recovery step applies them later.
        std::atomic<bool>          memberRenderOwed{ false };
        std::atomic<bool>          memberCheckOwed{ false };
        std::atomic<std::uint64_t> memberDomReadyDeferred{ 0 };  // the ready view, or 0
        std::atomic<bool>          memberDetailsQueued{ false };
        std::atomic<bool>          memberDetailsOwed{ false };
        std::atomic<bool>          memberSettingsQueued{ false };
        std::atomic<bool>          memberSettingsOwed{ false };
        std::atomic<bool>          memberHistoryQueued{ false };
        std::atomic<bool>          memberHistoryOwed{ false };
    };
}
