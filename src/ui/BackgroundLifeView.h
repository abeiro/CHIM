// The in-game Background Life page: the roster of the current load with each NPC's modes, state, last
// seen and last run, read from the server, plus where each NPC is now, read from the game. The page
// never calls the server; native code does, fenced by the load session and the opening.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include "core/LoadEpoch.h"

namespace chim {
    class BackgroundLifeView {
    public:
        // background_life.js sets window.chim4BglVersion; a page that answers another version is never shown.
        static constexpr auto PAGE_VERSION = "1";
        static constexpr auto ROSTER_PATH = "/api/v1/bgl/game-roster";
        static constexpr auto RULES_PATH = "/api/v1/bgl/npc-rules";
        // Most roster rows the page is sent; the server sends at most this many too.
        static constexpr std::size_t MAX_NPCS = 200;
        // Created after the other views; there is no new shortcut or saved setting.
        static void init();
        // The CHIM menu releases its focus before this view takes it.
        static void openFromMenu();
        // For a window that has already closed itself and given up focus, such as CHIM Actions.
        static void openAfterHandoff();
        // Save invalidation retires every response and removes all displayed rows.
        static void onGameEnding();
        // Used by the gameplay admission guards on the game thread.
        static bool isVisible() { return isOpen; }

    private:
        // DOM callbacks can arrive on another thread; generations invalidate the old page at once.
        static void onDomReady(std::uint64_t argGeneration);
        // Only commands of the current page and opening act; reads and writes also need the ready session.
        static void onCommand(std::string argJson, std::uint64_t argGeneration, std::uint64_t argEpoch);
        // How often, and for how long, a requested open waits for the released pause and focus to settle.
        static constexpr std::chrono::milliseconds SETTLE_INTERVAL{50};
        static constexpr std::chrono::milliseconds SETTLE_TIMEOUT{2000};
        // Starts the checks of one open under a new ticket, for the game that is loaded now.
        static void requestOpen();
        // One check of a requested open (game thread); see BrowserView::settleOpen.
        static void settleOpen(std::uint64_t argTicket, const LoadSession& argSession, std::chrono::steady_clock::time_point argDeadline);
        // Admission checks and the opening itself, once the game runs again without another view focused.
        static void open();
        // Reads the roster for this opening. The answer returns to the game thread, where each NPC's
        // live position is read before the rows are sent to the page.
        static void refresh(std::uint64_t argRequest = 0);
        // Enrols (argEnabled true) or removes one NPC through the server's rules write.
        static void writeEnabled(std::uint64_t argWrite, RE::FormID argActor, bool argEnabled);
        // Sends only constructed DTOs, never an HTTP body or error text.
        static void sendState(const std::string& argStatus, const std::string& argData = "null");
        static void sendWrite(std::uint64_t argWrite, const std::string& argOutcome, const std::string& argMessage);
        // Closes this view and opens the server's own page in the Server browser.
        static void openOnServer(bool argHistory);
        // Releases input and retires the current opening.
        static void close();
        static inline void* prisma = nullptr;
        static inline std::uint64_t view = 0;
        static inline std::atomic<std::uint64_t> latestGeneration{0};
        static inline std::uint64_t generation = 0;
        static inline std::uint64_t opening = 0;
        static inline std::uint64_t request = 0;
        static inline std::uint64_t write = 0;
        static inline bool compatible = false;
        static inline bool isOpen = false;
        static inline LoadSession session;
        // The NPC under the crosshair when the page opened, for Enrol; 0 when none.
        static inline RE::FormID targetActor = 0;
        static inline std::string targetName;
        // character_id => the actor found in this game by the last read, for Remove.
        static inline std::map<std::int64_t, RE::FormID> actorsById;
        // Changes when an open is requested, started or dropped, and on every close.
        static inline std::atomic<std::uint64_t> pendingOpen{0};
    };
}
