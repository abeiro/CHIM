// The two passive CHIM status displays, PrismaUI web views laid out like the original CHIM overlay
// card (Data/PrismaUI/views/CHIM4/overlay.html) and mini HUD (status_hud.html). Both show the same
// facts: the actor under the crosshair with its registration in this load, whether the server link
// is up, whether a voice line is playing, the active LLM mode and the targeted NPC's profile. The
// last two come from the server, read by native code only when a display is shown, comes back from
// behind a menu or the registered target changes. Neither view ever takes focus, sends a command or
// reads the server itself. See docs/design/prisma-overlays.md.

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
        static constexpr auto PAGE_VERSION = "4";
        // The game is read, and a changed state pushed, at most twice per second while a display is shown.
        static constexpr auto POLL_INTERVAL = std::chrono::milliseconds(500);
        // The server is read at most this often, and only for the events above; never by the poll alone.
        static constexpr auto SERVER_READ_INTERVAL = std::chrono::seconds(2);
        // Longest target name and profile name sent to a page, in bytes.
        static constexpr std::size_t MAX_NAME_BYTES = 128;
        static constexpr std::size_t MAX_PROFILE_BYTES = 64;
        // The setting CHIM Actions shows as LLM Profiles, read through the same route.
        static constexpr auto MODE_KEY = "llm.conversation_mode";

        // Creates both hidden views. Called once at kDataLoaded, after MasterMenuView::init().
        static void init();

        // Master menu buttons: close the menu, then show or hide one display. The two show the same
        // facts, so showing one hides the other; a display that cannot be shown tells the player why.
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

        // Reads the local facts once, adds the last server answers, and brings every shown panel up to
        // date. A game menu or a pause masks the panels: they are hidden and cleared until the game is
        // played again, and their return asks for a fresh server read.
        static void refresh();

        // Sends argFacts (a JSON object, or empty to clear the page) to argPanel, only when they
        // differ from what the page was sent last.
        static void push(Panel& argPanel, const std::string& argFacts);

        // Starts one read of the LLM mode and, for argCharacter above 0, of that NPC's profile name,
        // unless one is still running or the last started less than SERVER_READ_INTERVAL ago. The
        // answers are taken on the game thread, and only while they still belong to the newest read,
        // the same load and a shown display; the next refresh() shows them.
        static void readServer(std::int64_t argCharacter);

        // What the server said last, game thread only. character is the NPC the profile belongs to.
        struct ServerFacts {
            std::string mode;
            std::int64_t character = 0;
            std::string profile;
            bool profileKnown = false;
        };

        static inline void* prisma = nullptr;
        static inline Panel overlay{"overlay", "CHIM Status", "chim4OverlayVersion", "chim4OverlaySetState"};
        static inline Panel status{"status_hud", "The CHIM mini HUD", "chim4StatusHudVersion", "chim4StatusHudSetState"};
        // The load both displays belong to; a registration of any other load is never shown.
        static inline LoadSession session;
        static inline Clock::time_point nextPoll;
        static inline ServerFacts serverFacts;
        // A showing, an unmasking or a new target asks for a read; readServer() takes the request.
        static inline bool readWanted = false;
        static inline bool reading = false;
        // Changes with each read and each closing, so an answer of an earlier read is dropped.
        static inline std::uint64_t readGeneration = 0;
        static inline Clock::time_point nextRead;
    };
}
