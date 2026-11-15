// The Buy/Cancel dialog of a confirmed purchase, a PrismaUI web view styled like the original CHIM
// confirmation (Data/PrismaUI/views/CHIM4/confirmation.html). It only asks: it reads no inventory and
// moves nothing. ConfirmedTrading is its one caller, decides what the answer means and keeps the
// game's own message box for every case this view refuses. See docs/design/prisma-overlays.md.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace chim {
    // One dialog at a time. Every public method except onGameMenuChanged() runs on the game's main
    // thread; PrismaUI callbacks, which arrive on PrismaUI's own thread, are moved to the game thread
    // before they act.
    class ConfirmationView {
    public:
        static constexpr auto VIEW_PATH = "CHIM4/confirmation.html";
        // JavaScript functions: web -> native answer, native -> web state.
        static constexpr auto ANSWER_FUNCTION = "chim4ConfirmationAnswer";
        static constexpr auto SET_STATE_FUNCTION = "chim4ConfirmationSetState";
        // confirmation.js sets window.chim4ConfirmationVersion; only a page with this version is used.
        static constexpr auto PAGE_VERSION = "1";
        // Longest answer the page may send and longest question shown, in bytes.
        static constexpr std::size_t MAX_ANSWER_LENGTH = 128;
        static constexpr std::size_t MAX_MESSAGE_BYTES = 1024;

        // Receives the one answer of an opening, after the dialog gave its focus back. Called on the
        // game thread with the token and load epoch given to open(); argAccepted is true only for Buy.
        using AnswerHandler = void (*)(std::uint64_t argToken, std::uint64_t argEpoch, bool argAccepted);

        // Creates the hidden view. Called once at kDataLoaded.
        static void init();

        // Shows argMessage with Buy and Cancel and takes the keyboard and mouse without pausing the
        // game. Returns false, showing nothing, when the dialog cannot own the question: PrismaUI or a
        // compatible page is missing, a gamepad is enabled, a game menu or another focused view is
        // open, a dialog is already open or argEpoch is not the game being played. The caller then
        // uses the game's message box, so the two are never shown together.
        static bool open(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage, AnswerHandler argOnAnswer);

        // Called after each player update while the purchase of argToken waits. False when its dialog
        // is gone or was interrupted by a game menu (also one already closed again), a pause, a lost
        // focus, a reloaded page or a load;
        // the caller must then withdraw the purchase. Never true again for that opening.
        static bool isAnswerable(std::uint64_t argToken);

        // The purchase of argToken was withdrawn or expired: closes its dialog without an answer.
        static void close(std::uint64_t argToken);

        // A load or revert closes the dialog; an accept still on its way is discarded.
        static void onGameEnding();

        // Any thread, from the one existing menu listener, for every menu event. The opening of a game
        // menu that takes the screen or pauses the game ends the open dialog from this moment on, also
        // when that menu is closed again before the game thread runs: Buy no longer counts, a game
        // task closes the dialog, and isAnswerable() withdraws its purchase. Closings and every other
        // menu, PrismaUI's own focus menu included, do nothing.
        static void onGameMenuChanged(std::string_view argMenuName, bool argOpening);

        // True while the dialog is shown and owns the keyboard, for the guards of other inputs.
        static bool isVisible() { return isOpen; }

    private:
        // The page was loaded or reloaded: closes an open dialog and checks the new page's version.
        static void onDomReady(std::uint64_t argGeneration);

        // An answer from the page: {"opening", "answer": "buy" | "cancel"}. argOriginEpoch is
        // LoadEpoch::current() and argGeneration the newest page load when PrismaUI delivered it.
        static void onAnswer(const std::string& argJson, std::uint64_t argOriginEpoch, std::uint64_t argGeneration);

        // True while this dialog still owns the screen of the game it was opened in.
        static bool ownsScreen();

        // Gives the keyboard back, hides and empties the page, and retires the opening.
        static void retire();

        static inline void*         prisma = nullptr;
        static inline std::uint64_t view = 0;
        // Newest page load PrismaUI reported, counted on PrismaUI's thread.
        static inline std::atomic<std::uint64_t> latestDomGeneration = 0;
        // Openings of interrupting game menus seen so far, counted on the menu listener's thread.
        static inline std::atomic<std::uint64_t> menuInterruptions = 0;
        // Page state, game thread only. domGeneration is the page load taken in last.
        static inline bool          pageCompatible = false;
        static inline std::uint64_t domGeneration = 0;
        static inline bool          isOpen = false;
        // Changes on each opening and closing; the page echoes it, so a late or repeated click of an
        // earlier opening answers nothing.
        static inline std::uint64_t openingSequence = 0;
        // The purchase the open dialog asks about, the game it belongs to and who gets the answer.
        static inline std::uint64_t token = 0;
        static inline std::uint64_t openEpoch = 0;
        static inline AnswerHandler onAnswered = nullptr;
        // menuInterruptions when the dialog opened, game thread only. A higher count now means a game
        // menu opened over this dialog.
        static inline std::uint64_t openInterruptions = 0;
    };
}
