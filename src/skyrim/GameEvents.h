// Skyrim game events for the local game context: the SKSE load messages, the menu and
// player-cell sinks, the context updates they cause, the context listener that reaches
// both the chat panel and the master menu, and the recovery step that applies game-thread
// work whose own task could not be queued. One instance is created at plugin load, after
// the game voice, chat panel and master menu, and never destroyed.

#pragma once

#include "context.h"
#include "features/chat/ChatPanel.h"
#include "features/menu/MasterMenu.h"
#include "features/minihud/MiniHud.h"
#include "features/status/StatusBar.h"
#include "features/voice/GameVoice.h"
#include "skyrim/GameState.h"
#include "transport.h"

#include <cstdint>

namespace chim {
    // Every method except onContextChanged() runs on the game thread. A context change
    // wakes the publisher, closes the chat panel and the master menu and stops a spoken
    // reply; a menu change reaches the chat panel first, then the master menu, the voice,
    // the status bar and the MiniHUD.
    //
    // The SKSE listener, the GameContext listener and the recovery step handed to GameVoice,
    // ChatPanel and MasterMenu are plain function pointers with no user data, so the static entry points reach the one
    // instance through a private pointer that the constructor sets once, at plugin load
    // before the listener is registered or any worker starts.
    class GameEvents final {
    public:
        // Keeps references to the process-lifetime load state, context, chat panel, master
        // menu, game voice, status bar, MiniHUD and log, and makes this the instance the static entry
        // points use. argChatKey and argMenuKey are the configured keys handed to the chat
        // panel and the master menu at DataLoaded.
        GameEvents(GameState& argGameState, GameContext& argContext, ChatPanel& argChatPanel, MasterMenu& argMenu, GameVoice& argVoice, StatusBar& argStatusBar,
            MiniHud& argMiniHud, Log& argLog, std::uint32_t argChatKey, std::uint32_t argMenuKey);

        // One instance owns the sinks and the static entry-point pointer.
        GameEvents(const GameEvents&) = delete;
        GameEvents& operator=(const GameEvents&) = delete;

        // Plugin load: the running context publisher, or null when requests are unavailable.
        // Set once, before the publisher starts and before the game loads data.
        void setPublisher(ContextPublisher* argPublisher) { memberPublisher = argPublisher; }

        // Game thread: SKSE lifecycle messages. DataLoaded registers the sinks and the chat
        // panel; load and new-game messages move the load generation and the context revision.
        static void onSkseMessage(SKSE::MessagingInterface::Message* argMsg);

        // Any thread: the single GameContext change listener, registered at DataLoaded. It
        // tells the chat panel, the master menu, the status bar and the MiniHUD; each only
        // queues a game-thread task.
        static void onContextChanged();

        // Game thread: the recovery step given to GameVoice, ChatPanel and MasterMenu. Applies work
        // whose own task could not be queued; does nothing before the instance exists.
        static void runDeferredGameWork();

    private:
        // Follows the Main Menu and loading screens for the game context and lets the chat panel and voice react to menus.
        class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
        public:
            // Keeps a reference to the events object that owns this sink.
            explicit MenuSink(GameEvents& argOwner) : memberOwner(argOwner) {}

            // Game thread: applies deferred work, updates the menu flags and the context, then lets
            // the chat panel and voice react to the menu.
            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* argEvent, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;

        private:
            GameEvents& memberOwner;
        };

        // Starts a new context revision when the player enters a different cell.
        class PlayerCellSink final : public RE::BSTEventSink<RE::BGSActorCellEvent> {
        public:
            // Keeps a reference to the events object that owns this sink.
            explicit PlayerCellSink(GameEvents& argOwner) : memberOwner(argOwner) {}

            // Game thread: a cell entry by the player moves the context revision while the game is ready.
            RE::BSEventNotifyControl ProcessEvent(const RE::BGSActorCellEvent* argEvent, RE::BSTEventSource<RE::BGSActorCellEvent>*) override;

        private:
            GameEvents& memberOwner;
        };

        // Game thread. The context is ready only with a loaded game and neither the
        // Main Menu nor a loading screen open. argForce records a new revision even
        // if readiness did not change (load, menu, loading screen, new game).
        void updateContext(const char* argReason, bool argForce);

        // Game thread, at DataLoaded: reads the current menu state, registers the menu and
        // player-cell sinks once and logs which of them could be registered.
        void registerEventSinks();

        // Game thread: handles one SKSE lifecycle message for onSkseMessage().
        void handleMessage(const SKSE::MessagingInterface::Message& argMsg);

        // Game thread: applies the deferred work for runDeferredGameWork().
        void applyDeferredWork();

        static GameEvents* memberInstance;  // set once at plugin load, never cleared

        GameState&        memberGameState;
        GameContext&      memberContext;
        ChatPanel&        memberChatPanel;
        MasterMenu&       memberMenu;
        GameVoice&        memberVoice;
        StatusBar&        memberStatusBar;
        MiniHud&          memberMiniHud;
        Log&              memberLog;
        std::uint32_t     memberChatKey;
        std::uint32_t     memberMenuKey;
        ContextPublisher* memberPublisher = nullptr;  // set once at plugin load; null without a running publisher
        MenuSink          memberMenuSink{ *this };
        PlayerCellSink    memberCellSink{ *this };
    };
}
