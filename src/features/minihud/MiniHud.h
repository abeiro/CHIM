// The PrismaUI MiniHUD inside the game: one small read-only view (CHIM4/minihud.html) in
// the top-left corner that lists the nearby loaded people as the engine reported them at
// one moment, with their distance and whether they were alive, dead or in combat. It is a
// labelled snapshot, not a live list: it is captured once when the player switches it on
// and again only when the player asks for a refresh in the master menu, and it is cleared
// when the place, load or connection changes or a blocking menu opens. It never takes
// focus, pauses the game or captures input. The switch lasts for this game process only;
// it is off at start. One instance is created at plugin load and never destroyed.

#pragma once

#include "context.h"
#include "core/PluginConfig.h"
#include "features/minihud/MiniHudModel.h"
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
    // Every engine and Prisma call runs on the game thread. The capture reads the engine's
    // list of high-process actors on the game thread, examines at most
    // MiniHudModel::MAX_SCAN_CANDIDATES of them and keeps only copied values: no actor,
    // handle or engine pointer outlives the capture. There is no timer, polling, worker or
    // HTTP: the snapshot changes only on the master menu's switch and Refresh commands, and
    // context and menu events only clear or hide it. Renders are coalesced into at most one
    // queued task and sent only when the snapshot changed. The MiniHUD is optional: no failure
    // while capturing, building or sending a snapshot leaves it; such a failure is logged, the
    // view is hidden when possible and the render is owed to the recovery step.
    //
    // Blocking menus are tracked from their own open and close events (the same set the
    // status bar uses), so a render queued before a menu opened never shows the MiniHUD under it.
    //
    // PrismaUI's DOM-ready callback is a plain function pointer with no user data, so it
    // reaches the one instance through a private pointer that the constructor sets once,
    // at plugin load before the view is created.
    class MiniHud final {
    public:
        // Startup-only, immutable before views are created; no new command or settings writer.
        void configureAppearance(const PluginConfig& argConfig) { memberAppearance = argConfig.appearanceJson(); }

        // Keeps references to the process-lifetime load state, context and log.
        MiniHud(GameState& argGameState, GameContext& argContext, Log& argLog);

        // One instance owns the view and the static callback pointer.
        MiniHud(const MiniHud&) = delete;
        MiniHud& operator=(const MiniHud&) = delete;

        // Game thread, at DataLoaded: creates the hidden view. Without PrismaUI or with a
        // failed view the MiniHUD stays unavailable and the menu says so.
        void init();

        // Game thread: true when the view was created and its page loaded.
        [[nodiscard]] bool isAvailable() const { return memberView != 0 && memberDomReady; }

        // Game thread: the player's choice for this game process.
        [[nodiscard]] bool isEnabled() const { return memberEnabled; }

        // Game thread, from the master menu: switching on captures the nearby people once;
        // switching off drops the snapshot. The result is shown at once.
        void setEnabled(bool argEnabled);

        // Game thread, from the master menu's Refresh command: captures the nearby people
        // again while the MiniHUD is on, and shows the new snapshot.
        void refresh();

        // Any thread (GameContext listener): queues at most one render, which clears a
        // snapshot taken in an earlier context.
        void onContextChanged();

        // Game thread: records a blocking menu as open or closed. An opening blocking menu
        // clears the snapshot and hides the MiniHUD at once. Never throws.
        void onMenu(std::string_view argMenu, bool argOpening) noexcept;

        // Game thread: marks the page ready whose DOM-ready task could not be queued.
        void applyDeferredDomReady();

        // Game thread: sends the snapshot that could not be queued or sent.
        void applyDeferredRender() noexcept;

    private:
        std::string memberAppearance; // Copied bounded startup metadata; read on the game thread only.
        // Prisma thread: the page of argView finished loading.
        static void domReadyCallback(std::uint64_t argView);

        // Game thread: reads the nearby loaded people (see the class comment). Returns an
        // UNAVAILABLE snapshot when the player, the cell or the actor list cannot be read.
        static MiniHudSnapshot readNearby();

        // Game thread: replaces the snapshot with a new capture fenced to the current context
        // and load. Outside a ready game or under a blocking menu nothing is read and the
        // snapshot is left cleared. A failure becomes an UNAVAILABLE snapshot and is logged.
        void capture() noexcept;

        // Game thread: derives the current snapshot and, when it changed, sends it and shows
        // or hides the view. A snapshot from another context or load is dropped first.
        void render() noexcept;

        // Game thread, from render() after a failure: forgets the last snapshot sent, owes a
        // new one, hides the view if possible and logs the failure.
        void recoverRenderFailure(std::exception_ptr argError) noexcept;

        // Any thread: queues at most one render task, or owes the render when it cannot.
        void requestRender() noexcept;

        // Game thread: marks the current view ready, once.
        void domReady(std::uint64_t argView);

        // Prisma thread: queues domReady(), or keeps the view for the recovery step.
        void onDomReady(std::uint64_t argView);

        static MiniHud* memberInstance;  // set once at plugin load, never cleared

        GameState&   memberGameState;
        GameContext& memberContext;
        Log&         memberLog;

        // Game thread only.
        PRISMA_UI_API::IVPrismaUI1* memberPrisma = nullptr;  // set once at DataLoaded
        std::uint64_t               memberView = 0;          // PrismaView; 0 when unavailable
        bool                        memberDomReady = false;
        bool                        memberEnabled = false;   // off at start; not saved
        MiniHudSnapshot             memberSnapshot;          // the latest capture, or cleared
        std::uint64_t               memberCaptureCount = 0;  // never reset, so capture numbers only grow
        MiniHudModel                memberModel;             // the last snapshot sent
        BlockingMenuSet             memberBlockingMenus;     // blocking menus open by their events

        // Any thread.
        std::atomic<bool>          memberRenderQueued{ false };
        // Set when a render could not be queued or sent, or the page's DOM-ready task could
        // not be queued; the recovery step applies them later.
        std::atomic<bool>          memberRenderOwed{ false };
        std::atomic<std::uint64_t> memberDomReadyDeferred{ 0 };  // the ready view, or 0
    };
}
