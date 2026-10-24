// The PrismaUI status bar inside the game: one small view (CHIM4/status.html) in the
// top-right corner that shows the server connection and the state of the open chat:
// its person, whether a reply is awaited, being prepared or being spoken, and how the
// last request ended. It never takes focus, pauses the game or captures input. The
// player switches it on or off in the master menu for this game process only; it is
// off at start. One instance is created at plugin load and never destroyed.

#pragma once

#include "context.h"
#include "core/PluginConfig.h"
#include "features/status/StatusModel.h"
#include "skyrim/GameState.h"
#include "transport.h"

#include <atomic>
#include <cstdint>
#include <exception>
#include <string_view>

namespace PRISMA_UI_API {
    class IVPrismaUI1;
}

namespace chim {
    // Every engine and Prisma call runs on the game thread. The status bar is updated
    // only by existing events: chat panel renders (game thread), context changes (any
    // thread, which only queue a task) and menu events. Requests are coalesced into at
    // most one queued render, and render() sends a snapshot only when it changed. The
    // chat activity and the view are used on the game thread only, so no lock is needed.
    // The status bar is optional: no failure while building or sending a snapshot leaves
    // it; such a failure is logged, the bar is hidden when possible and the snapshot is
    // owed to the recovery step, so it never interrupts the chat panel or the game.
    //
    // Blocking menus are tracked from their own open and close events, so a render queued
    // before a menu opened never shows the bar under it, whatever the engine reports yet.
    //
    // PrismaUI's DOM-ready callback is a plain function pointer with no user data, so it
    // reaches the one instance through a private pointer that the constructor sets once,
    // at plugin load before the view is created.
    class StatusBar final {
    public:
        // Startup-only, immutable before views are created; no new command or settings writer.
        void configureAppearance(const PluginConfig& argConfig) { memberAppearance = argConfig.appearanceJson(); }

        // Keeps references to the process-lifetime load state, context and log.
        StatusBar(GameState& argGameState, GameContext& argContext, Log& argLog);

        // One instance owns the view and the static callback pointer.
        StatusBar(const StatusBar&) = delete;
        StatusBar& operator=(const StatusBar&) = delete;

        // Game thread, at DataLoaded: creates the hidden view. Without PrismaUI or with a
        // failed view the status bar stays unavailable and the menu says so.
        void init();

        // Game thread: true when the view was created and its page loaded, so the menu
        // offers the switch only when the bar can really be shown.
        [[nodiscard]] bool isAvailable() const { return memberView != 0 && memberDomReady; }

        // Game thread: the player's choice for this game process.
        [[nodiscard]] bool isEnabled() const { return memberEnabled; }

        // Game thread, from the master menu: switches the status bar on or off and
        // shows the result at once.
        void setEnabled(bool argEnabled);

        // Game thread, from ChatPanel::render() after its lock is released and after the
        // chat page was sent its snapshot: keeps the chat panel's latest state and queues
        // one render. Never throws, so it cannot disturb the chat panel.
        void onChatActivity(ChatActivity&& argActivity) noexcept;

        // Any thread (GameContext listener): queues at most one render.
        void onContextChanged();

        // Game thread: records a blocking menu as open or closed. An opening blocking menu
        // hides the bar at once; any other menu change queues a render. Never throws.
        void onMenu(std::string_view argMenu, bool argOpening) noexcept;

        // Game thread: marks the page ready whose DOM-ready task could not be queued.
        void applyDeferredDomReady();

        // Game thread: sends the snapshot that could not be queued or sent.
        void applyDeferredRender() noexcept;

    private:
        std::string memberAppearance; // Copied bounded startup metadata; read on the game thread only.
        // Prisma thread: the page of argView finished loading.
        static void domReadyCallback(std::uint64_t argView);

        // Game thread: derives the current snapshot and, when it changed, sends it and
        // shows or hides the view. A failure is contained here (see the class comment).
        void render() noexcept;

        // Game thread, from render() after a failure: forgets the last snapshot, owes a
        // new one, hides the bar if possible and logs the failure.
        void recoverRenderFailure(std::exception_ptr argError) noexcept;

        // Any thread: queues at most one render task, or owes the render when it cannot.
        void requestRender() noexcept;

        // Game thread: marks the current view ready, once.
        void domReady(std::uint64_t argView);

        // Prisma thread: queues domReady(), or keeps the view for the recovery step.
        void onDomReady(std::uint64_t argView);

        static StatusBar* memberInstance;  // set once at plugin load, never cleared

        GameState&   memberGameState;
        GameContext& memberContext;
        Log&         memberLog;

        // Game thread only.
        PRISMA_UI_API::IVPrismaUI1* memberPrisma = nullptr;  // set once at DataLoaded
        std::uint64_t               memberView = 0;          // PrismaView; 0 when unavailable
        bool                        memberDomReady = false;
        bool                        memberEnabled = false;   // off at start; not saved
        ChatActivity                memberChat;              // the chat panel's latest state
        StatusModel                 memberModel;             // the last snapshot sent
        BlockingMenuSet             memberBlockingMenus;     // blocking menus open by their events

        // Any thread.
        std::atomic<bool>          memberRenderQueued{ false };
        // Set when a render could not be queued or sent, or the page's DOM-ready task
        // could not be queued; the recovery step applies them later.
        std::atomic<bool>          memberRenderOwed{ false };
        std::atomic<std::uint64_t> memberDomReadyDeferred{ 0 };  // the ready view, or 0
    };
}
