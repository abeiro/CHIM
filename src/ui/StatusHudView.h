// The two passive CHIM status displays, PrismaUI web views laid out like the original CHIM overlay
// card (Data/PrismaUI/views/CHIM4/overlay.html) and mini HUD (status_hud.html). Both show the same
// three local facts and nothing else: the actor under the crosshair with its registration in this
// load, whether the server link is up, and whether a voice line is playing. Neither view ever takes
// focus, sends a command or reads the server. See docs/design/prisma-overlays.md.

#pragma once

#include "core/LoadEpoch.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

namespace chim {
    // Owns both displays. Every public method except onGameMenuChanged() runs on the game's main
    // thread; PrismaUI callbacks, which arrive on PrismaUI's own thread, are moved to the game thread
    // before they act.
    class StatusHudView {
    public:
        static constexpr auto OVERLAY_PATH = "CHIM4/overlay.html";
        static constexpr auto STATUS_PATH = "CHIM4/status_hud.html";
        // Each page script sets its own version global; a page that answers another version is never shown.
        static constexpr auto PAGE_VERSION = "1";
        // The game is read, and a changed state pushed, at most twice per second while a display is shown.
        static constexpr auto POLL_INTERVAL = std::chrono::milliseconds(500);
        // Longest target name sent to a page, in bytes.
        static constexpr std::size_t MAX_NAME_BYTES = 128;

        // Creates both hidden views. Called once at kDataLoaded, after MasterMenuView::init().
        static void init();

        // Master menu buttons: close the menu, then show or hide one display. They are independent,
        // and a display that cannot be shown tells the player why.
        static void toggleOverlayFromMenu();
        static void toggleStatusFromMenu();

        // What the master menu may show as each button's pressed state.
        static bool isOverlayVisible() { return overlay.shown; }
        static bool isStatusVisible() { return status.shown; }

        // Hides both displays and clears what they showed.
        static void closeAll();

        // A load or revert: nothing of the earlier game stays on screen.
        static void onGameEnding() { closeAll(); }

        // Called after each player update. Costs two flag reads while nothing is shown; otherwise it
        // reads the game at most every POLL_INTERVAL and pushes only a state that changed.
        static void poll(RE::PlayerCharacter& argPlayer);

        // Any thread, from the one existing menu listener: a game menu opened or closed. The player
        // update stops while the game is paused, so this is what hides the displays behind a pausing
        // menu and brings them back at once afterwards.
        static void onGameMenuChanged();

    private:
        using Clock = std::chrono::steady_clock;

        // One of the two views with its page state. Game thread only, except latestPage.
        struct Panel {
            // Short name used in logs, in the page check answer and in notices.
            const char* name = "";
            const char* title = "";
            const char* versionGlobal = "";
            const char* setStateFunction = "";
            std::uint64_t view = 0;
            // Newest page load PrismaUI reported, counted on PrismaUI's thread.
            std::atomic<std::uint64_t> latestPage{0};
            // The page load taken in last, and whether it answered PAGE_VERSION.
            std::uint64_t page = 0;
            bool compatible = false;
            // Shown by the player; masked while a game menu or a pause covers the game.
            bool shown = false;
            bool masked = false;
            // Changes on each showing and hiding; the page ignores a state of an earlier one.
            std::uint64_t opening = 0;
            // The facts last pushed to this page; empty forces the next push.
            std::string lastSent;
        };

        // Creates one hidden view below the CHIM windows. argOnPageLoaded is that panel's own PrismaUI
        // callback, because PrismaUI's callback cannot carry data.
        static void createPanel(Panel& argPanel, const char* argPath, void (*argOnPageLoaded)(std::uint64_t argView));

        // PrismaUI's thread: counts the page load at once, so the replaced page is refused from this
        // moment on, and hands it to the game thread.
        static void onPageLoaded(Panel& argPanel);

        // The page of argPanel was loaded or reloaded: hides it and asks the new page for its version.
        static void onDomReady(Panel& argPanel, std::uint64_t argGeneration);

        // The answer "<name>/<version>/<page load>" of a page check; only the newest load of a panel
        // with PAGE_VERSION makes that panel usable.
        static void onPageChecked(const std::string& argAnswer);

        // Shows a hidden argPanel or hides a shown one, after the master menu gave its focus up.
        static void toggle(Panel& argPanel);

        // Tells the page of argPanel to clear what it showed and hides the view.
        static void hide(Panel& argPanel);

        // Reads the three facts once and brings every shown panel up to date. A game menu or a pause
        // masks the panels: they are hidden and cleared until the game is played again.
        static void refresh();

        // Sends argFacts (a JSON object, or empty to clear the page) to argPanel, only when they
        // differ from what the page was sent last.
        static void push(Panel& argPanel, const std::string& argFacts);

        static inline void* prisma = nullptr;
        static inline Panel overlay{"overlay", "CHIM Status", "chim4OverlayVersion", "chim4OverlaySetState"};
        static inline Panel status{"status_hud", "The CHIM mini HUD", "chim4StatusHudVersion", "chim4StatusHudSetState"};
        // The load both displays belong to; a registration of any other load is never shown.
        static inline LoadSession session;
        static inline Clock::time_point nextPoll;
    };
}
