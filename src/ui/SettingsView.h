// The CHIM Actions menu, a PrismaUI web view (Data/PrismaUI/views/CHIM4/settings_menu.html) laid out
// like the original CHIM Actions menu. It shows which chat model mode is active and, for the NPC
// under the crosshair, which profile it uses. It also hands over to the chat and starts Soulgaze for
// the NPC who would answer when the menu opened. Native code owns every server request; the page only
// picks among fixed actions. Actions CHIM 4 does not offer stay on the page, disabled.

#pragma once

#include "core/LoadEpoch.h"
#include "features/vision/ManualCapture.h"
#include "net/ApiClient.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace chim {
    // The NPC chosen to answer a line; see features/dialogue/DialogueRequests.h.
    struct DialogueTarget;

    // Single CHIM Actions menu. Every public method runs on the game's main thread; PrismaUI and
    // HTTP callbacks are moved to the game thread before they act.
    class SettingsView {
    public:
        static constexpr auto VIEW_PATH = "CHIM4/settings_menu.html";
        // JavaScript functions: web -> native command, native -> web state and save outcome.
        static constexpr auto COMMAND_FUNCTION = "chim4ActionsCommand";
        static constexpr auto SET_STATE_FUNCTION = "chim4ActionsSetState";
        static constexpr auto SAVE_RESULT_FUNCTION = "chim4ActionsSaveResult";
        // settings_menu.js sets window.chim4ActionsVersion; only a page of this version is opened.
        static constexpr auto PAGE_VERSION = "5";
        // Longest command the page may send; a longer one is malformed and ignored.
        static constexpr std::size_t MAX_COMMAND_LENGTH = 256;
        // After the menu gave up the keyboard for the chat or for Soulgaze, the game is checked this
        // often until it runs again without the menu. Nothing is started once this long has passed
        // on the clock, however late a waiting check runs.
        static constexpr std::chrono::milliseconds SETTLE_INTERVAL{50};
        static constexpr std::chrono::milliseconds SETTLE_TIMEOUT{2000};
        // Soulgaze starts only when two checks at least this far apart on the clock both found the
        // menu hidden, unfocused and the game running. Checks run one after another in one frame are
        // closer than this. It does not prove that a frame without the menu was drawn.
        static constexpr std::chrono::milliseconds SETTLE_SEPARATION{30};
        static constexpr std::size_t MAX_LABEL_LENGTH = 128;
        static constexpr std::size_t MAX_PROFILES = 100;
        // The setting that holds the active chat model mode, and the modes it accepts.
        static constexpr auto MODE_KEY = "llm.conversation_mode";
        // Most NPCs whose last save has an unknown outcome that are remembered one by one. Beyond this
        // every save is refused until the game is restarted.
        static constexpr std::size_t MAX_FENCES = 64;
        // The native PATCH queue is available. The current view and record still gate each save.
        static constexpr bool WRITE_AVAILABLE = true;

        // Creates the hidden view. Called once at kDataLoaded, after the CHIM menu.
        static void init();
        // Opens the menu in place of the CHIM menu, which must give up its own focus first.
        static void openFromMenu();
        // A load or new game closes the menu, withdraws a save not yet sent and retires every answer.
        static void onGameEnding();
        // True while the menu is shown and owns the keyboard (game thread).
        static bool isVisible() { return isOpen; }
        // Starts Soulgaze for CHIM Chat, which noted argListener with its actor pinned when it opened
        // and has already closed itself (game thread). The same handoff as this menu's Soulgaze
        // button follows: it waits for the game to run again and captures only for that very actor
        // in that same game argSession, while the game window is in the foreground. It replaces any
        // handoff still waiting, and ends when the chat opens again after argChatOpening or its page
        // argChatPage is replaced, even if the chat closed again before the next check. Without
        // argCapture it describes the scene; with it, it stores the look of the place (argListener may
        // then be null and is not compared) or the portrait of argListener (ManualCapture).
        static void handOffSoulgaze(const LoadSession& argSession, const DialogueTarget* argListener, std::uint64_t argChatOpening,
            std::uint64_t argChatPage, std::optional<ManualCapture::Subject> argCapture = std::nullopt);

    private:
        // Called with the JSON object of a 200 answer, on the game thread, while the opening is current.
        using BodyHandler = std::function<void(const nlohmann::json&)>;

        // The page was loaded or reloaded (game thread): closes the menu and checks the new page.
        static void onDomReady(std::uint64_t argGeneration);
        // A command from the page (game thread): {"action": "close" | "save" | "chat" | "narrator" |
        // "director" | "soulgaze" | "wait" | "follow" | "halt", "opening", ...}.
        static void onCommand(const std::string& argJson, std::uint64_t argGeneration, std::uint64_t argEpoch);
        // Closes the menu and, when argOwned says it still held the keyboard in its own game, waits
        // for the game to run again and then opens the chat (argToChat) in the mode the command chose,
        // or starts Soulgaze for the NPC noted when the menu opened.
        static void handOff(bool argToChat, bool argOwned);
        // Closes the menu and, when argOwned holds, gives the order: "wait" or "follow" to the NPC the
        // menu opened on, as a player order, or "halt" (Cancel reply, then every CHIM order ends).
        static void giveOrder(const std::string& argAction, bool argOwned);
        // Starts the checks of one handoff under the current ticket, for the window argFrom names in
        // the log ("actions_menu" or "chat"). argListener may be null and is copied. argChatOpening and
        // argChatPage are the chat opening and page load a chat handoff came from, 0 for this menu.
        static void startHandoff(bool argToChat, const char* argFrom, const LoadSession& argSession, const DialogueTarget* argListener,
            std::uint64_t argChatOpening = 0, std::uint64_t argChatPage = 0);
        // One check of a handoff (game thread). Does nothing while the menu is still shown, focused
        // or pausing the game. Once the game runs again it opens the chat or starts the capture, but
        // only in the game argSession with no other window or game menu open, and never for another
        // actor than argListener, the NPC noted when the menu or the chat opened (null when there was
        // none). A handoff that was replaced does nothing; one past argDeadline gives up.
        // argClearSince belongs to this handoff alone: the time of the first check in a row that
        // found the game running, which Soulgaze needs SETTLE_SEPARATION before it starts. A handoff
        // from the chat (argChatOpening not 0) also ends once the chat opened again or its page was
        // replaced, and waits for the game window to be in the foreground.
        static void settleHandoff(std::uint64_t argTicket, bool argToChat, const char* argFrom, const LoadSession& argSession,
            const DialogueTarget* argListener, std::uint64_t argChatOpening, std::uint64_t argChatPage,
            std::chrono::steady_clock::time_point argDeadline, std::optional<std::chrono::steady_clock::time_point>& argClearSince);
        // Reads the active mode and, for a registered target, the profile slots and its profile.
        static void refresh();
        // Queues one GET for this opening and hands its JSON object to argOnBody.
        static void fetch(const std::string& argPath, BodyHandler argOnBody);
        // Checks a "save" command against what this opening showed and queues its one request.
        static void save(const nlohmann::json& argCommand);
        // The answer of the save in flight arrived (game thread). argOutcome is one of the words of
        // sendSaveResult(); the page hears it only while everything the save was made for still holds.
        // argNewMode is the mode a confirmed mode save stored, else empty.
        static void finishWrite(std::uint64_t argToken, const char* argOutcome, const std::string& argOwner,
            const std::string& argNewMode, int argStatus);
        // Routes a fixed settings command through the shared queue and its send admission checks.
        // argCanSend is the check ApiClient must run on its worker right before sending: it reads two
        // atomics only, and is false once the menu closed or the page reloaded.
        static bool queueWrite(const std::string& argPath, nlohmann::json argBody, ApiClient::Callback argCallback,
            std::uint64_t argEpoch, std::function<bool()> argCanSend);
        // Remembers that the last save of argOwner ("mode" or "npc:<id>") may or may not be stored.
        // Saves of it are refused until an opening after argOpening reads it well; a failed read
        // changes nothing.
        static void fence(const std::string& argOwner, std::uint64_t argOpening);
        static bool isFenced(const std::string& argOwner);
        // This opening read argOwner well: lifts a fence set in an earlier opening.
        static void reconcile(const std::string& argOwner);
        // The fence name of the target NPC; empty without a registered target.
        static std::string targetOwner();
        // Gives the keyboard back to the game, hides the page and retires its receipts.
        static void close();
        // Sends the page what this opening shows; argData holds only fields built here.
        static void sendState(const char* argStatus, const nlohmann::json& argData = nullptr);
        // Tells the page how save argWrite ended, with the same words as ConfigManagerView: "saved",
        // "conflict", "refused", "not_sent", "unknown", "unreconciled", "unavailable", "busy" or "invalid".
        static void sendSaveResult(std::uint64_t argWrite, const char* argOutcome);

        static inline void*         prisma = nullptr;
        static inline std::uint64_t view = 0;
        // Newest page load PrismaUI reported, counted on PrismaUI's thread.
        static inline std::atomic<std::uint64_t> latestGeneration{0};
        // Changes whenever a save that was queued but not yet sent must not be sent any more: on every
        // close, which a load and a page reload cause too. Written on the game thread, read by the
        // HTTP worker through the send check of a save.
        static inline std::atomic<std::uint64_t> admission{0};
        // Changes on every opening and close, when the chat starts a Soulgaze handoff and when a
        // handoff ends, so a handoff still waiting for the game to run again is dropped. Written on the game thread, read by the short wait
        // of a handoff.
        static inline std::atomic<std::uint64_t> handoff{0};
        // Game thread only from here on. generation is the page load taken in last.
        static inline std::uint64_t generation = 0;
        static inline bool          compatible = false;
        static inline bool          isOpen = false;
        // Change on every opening and save; the page echoes them, so a late answer or click does nothing.
        static inline std::uint64_t opening = 0;
        static inline std::uint64_t write = 0;
        // The save in flight: its number among all saves of this process (0 when none), the opening it
        // was made in and the number the page gave it. It outlives a close, because its answer still
        // decides what is stored.
        static inline std::uint64_t pendingWrite = 0;
        static inline std::uint64_t pendingOpening = 0;
        static inline std::uint64_t pendingSerial = 0;
        static inline std::uint64_t lastWriteToken = 0;
        // The game the menu was opened in.
        static inline LoadSession   session;
        // The NPC under the crosshair when the menu opened: its name, and its server ID when this
        // game registered it (0 otherwise). Never changes while the menu is open.
        static inline std::string   targetName;
        static inline std::int64_t  targetCharacter = 0;
        // What this opening read; a save may only name these.
        static inline bool          modeKnown = false;
        static inline bool          modeStored = false;
        static inline std::string   mode;
        static inline bool          targetKnown = false;
        // True while the target's profile is locked: the menu shows it and assigns nothing.
        static inline bool          targetLocked = false;
        static inline std::set<std::int64_t> slotProfiles;
        // What has a last save of unknown outcome, each with the opening the save was made in. Kept
        // across closing and loading: only a later opening that reads it well lifts one.
        static inline std::map<std::string, std::uint64_t> fences;
        static inline bool          fenceOverflow = false;
    };
}
