// The Settings window, a PrismaUI web view (Data/PrismaUI/views/CHIM4/config_manager.html) laid out
// like the original CHIM Settings hub: Global Settings, Profiles and CHIM NPCs. Native code owns every
// server request. The page only names what to read or save from a fixed list, and receives values
// picked field by field from the server's answer, never an answer as a whole. PrismaUI stays in src/ui.

#pragma once

#include "core/LoadEpoch.h"
#include "net/ApiClient.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>

namespace chim {
    // Single Settings window. Every public method runs on the game's main thread; PrismaUI and HTTP
    // callbacks are moved to the game thread before they act.
    class ConfigManagerView {
    public:
        static constexpr auto VIEW_PATH = "CHIM4/config_manager.html";
        // JavaScript functions: web -> native command, native -> web state and save outcome.
        static constexpr auto COMMAND_FUNCTION = "chim4ConfigCommand";
        static constexpr auto SET_STATE_FUNCTION = "chim4ConfigSetState";
        static constexpr auto SAVE_RESULT_FUNCTION = "chim4ConfigSaveResult";
        // config_manager.js sets window.chim4ConfigVersion; only a page of this version is opened.
        static constexpr auto PAGE_VERSION = "1";
        // Longest command the page may send (a save of several long texts); a longer one is ignored.
        static constexpr std::size_t MAX_COMMAND_LENGTH = 64 * 1024;
        // Longest text shown or saved, in bytes. A longer stored text is shown as not editable here,
        // so it is never cut and then saved back shortened.
        static constexpr std::size_t MAX_TEXT_LENGTH = 8000;
        static constexpr std::size_t MAX_LABEL_LENGTH = 128;
        static constexpr std::size_t MAX_SEARCH_LENGTH = 64;
        // List sizes asked of the server and accepted from it.
        static constexpr std::size_t NPC_PAGE_SIZE = 24;
        static constexpr std::size_t MAX_PROFILES = 100;
        static constexpr std::size_t MAX_SETTINGS = 300;
        static constexpr std::size_t MAX_OPTIONS = 200;
        // Most records whose last save has an unknown outcome that are remembered one by one. Beyond
        // this every save is refused until the game is restarted.
        static constexpr std::size_t MAX_FENCES = 64;
        // False until queueWrite() can send: every save route of the server's edit API is PATCH and
        // ApiClient offers GET and POST only. The page shows its Save buttons disabled while false.
        // Setting this to true alone enables nothing: queueWrite() must first hand the request and
        // its send check to a queued PATCH of ApiClient (see queueWrite()).
        static constexpr bool WRITE_AVAILABLE = false;

        // Creates the hidden view. Called once at kDataLoaded, after the CHIM menu.
        static void init();
        // Opens the window in place of the CHIM menu, which must give up its own focus first.
        static void openFromMenu();
        // A load or new game closes the window, withdraws a save not yet sent and retires every answer.
        static void onGameEnding();
        // True while the window is shown and owns the keyboard (game thread).
        static bool isVisible() { return isOpen; }

    private:
        // Called with the JSON object of a 200 answer, on the game thread, while the read is current.
        using BodyHandler = std::function<void(const nlohmann::json&)>;

        // The page was loaded or reloaded (game thread): closes the window and checks the new page.
        static void onDomReady(std::uint64_t argGeneration);
        // A command from the page (game thread): {"action": "close" | "read" | "save", "opening", ...}.
        // Commands of an earlier opening, page or game do nothing.
        static void onCommand(const std::string& argJson, std::uint64_t argGeneration, std::uint64_t argEpoch);
        // Starts the read named by a "read" command; each new read retires the previous one.
        static void read(const nlohmann::json& argCommand, std::uint64_t argRequest);
        // Queues one GET for the current read and hands its JSON object to argOnBody.
        static void fetch(const std::string& argPath, BodyHandler argOnBody);
        // The five reads: each asks the server and sends the page the fields it may show.
        static void readGlobals();
        static void readProfiles();
        static void readProfile(std::int64_t argId);
        static void readNpcs(const nlohmann::json& argCommand);
        static void readNpc(std::int64_t argId);
        // What the completed read showed, and so what a save may name. Emptied when any read starts
        // and when the window closes; filled only when a read of the global settings, of one profile
        // or of one NPC ends well.
        struct Loaded {
            // The read these values came from; 0 while nothing may be saved.
            std::uint64_t request = 0;
            // "globals", "profile:<id>" or "npc:<id>", and the record's ID (0 for globals).
            std::string  owner;
            std::int64_t id = 0;
            // Global settings shown with an editable control.
            std::set<std::string> globalKeys;
            // Columns of the record shown as editable ("npc_favorite" stands for the favorite switch).
            std::set<std::string> columns;
            // Overrides of the record shown with an editable control.
            std::set<std::string> settingKeys;
            // Profiles an NPC may be given.
            std::set<std::int64_t> profileIds;
        };
        // One save as it was checked: where it goes, what it sends and what its answer must confirm.
        struct WriteIntent;

        // Checks a "save" command against the completed read and queues its one request.
        static void save(const nlohmann::json& argCommand);
        // Fills argIntent from a save command, or returns false when the command is not allowed.
        static bool buildWrite(const nlohmann::json& argCommand, WriteIntent& argIntent);
        // True when a 200 answer names the record and holds every value of the save it answers. Reads
        // only its arguments, so it may run on the HTTP worker.
        static bool isAcknowledged(const WriteIntent& argIntent, const nlohmann::json& argAnswer);
        // The answer of the save in flight arrived (game thread). argOutcome is one of the words of
        // sendSaveResult(); the page hears it only while everything the save was made for still holds.
        static void finishWrite(std::uint64_t argToken, const char* argOutcome, int argStatus);
        // Sends one PATCH. Returns false, without sending, while ApiClient cannot (WRITE_AVAILABLE).
        // argCanSend is the check ApiClient must run on its worker right before sending: it reads two
        // atomics only, and is false once the window closed, another read started or the page reloaded.
        static bool queueWrite(const std::string& argPath, nlohmann::json argBody, ApiClient::Callback argCallback,
            std::uint64_t argEpoch, std::function<bool()> argCanSend);
        // Remembers that the last save of argOwner may or may not be stored. Saves of it are refused
        // until a read of it that started after read argRequest ends well; a failed read changes nothing.
        static void fence(const std::string& argOwner, std::uint64_t argRequest);
        static bool isFenced(const std::string& argOwner);
        // The current read of argOwner ended well: lifts a fence set before this read started.
        static void reconcile(const std::string& argOwner);
        // The owner name of what the current read is of; empty for the two lists.
        static std::string readingOwner();
        // Gives the keyboard back to the game, hides the page and retires its receipts.
        static void close();
        // Sends the page the state of the current read; argData holds only fields built here.
        static void sendState(const char* argStatus, const nlohmann::json& argData = nullptr);
        // Tells the page how save argWrite ended: "saved", "conflict", "refused", "not_sent",
        // "unknown", "unreconciled", "unavailable", "busy" or "invalid".
        static void sendSaveResult(std::uint64_t argWrite, const char* argOutcome);

        static inline void*         prisma = nullptr;
        static inline std::uint64_t view = 0;
        // Newest page load PrismaUI reported, counted on PrismaUI's thread.
        static inline std::atomic<std::uint64_t> latestGeneration{0};
        // Changes whenever a save that was queued but not yet sent must not be sent any more: on every
        // close (which a load and a page reload cause too) and every read start. Written on the game
        // thread, read by the HTTP worker through the send check of a save.
        static inline std::atomic<std::uint64_t> admission{0};
        // Game thread only from here on. generation is the page load taken in last.
        static inline std::uint64_t generation = 0;
        static inline bool          compatible = false;
        static inline bool          isOpen = false;
        // Change on every opening, read and save; the page echoes them, so a late answer or click of
        // an earlier one does nothing.
        static inline std::uint64_t opening = 0;
        static inline std::uint64_t request = 0;
        static inline std::uint64_t write = 0;
        // The save in flight: its number among all saves of this process (0 when none), and the
        // opening, read, page load, game, record and page number it was made for. It outlives a
        // close, because its answer still decides what is stored.
        static inline std::uint64_t pendingWrite = 0;
        static inline std::uint64_t pendingOpening = 0;
        static inline std::uint64_t pendingRequest = 0;
        static inline std::uint64_t pendingPage = 0;
        static inline std::uint64_t pendingSerial = 0;
        static inline LoadSession   pendingSession;
        static inline std::string   pendingOwner;
        static inline std::uint64_t lastWriteToken = 0;
        // What the current read is of ("globals", "profile", ...) and the record it names, if any.
        static inline std::string   reading;
        static inline std::int64_t  readingId = 0;
        // The game the window was opened in.
        static inline LoadSession   session;
        static inline Loaded        loaded;
        // Records whose last save has an unknown outcome, each with the read that was current when the
        // save was queued. Kept across closing and loading: only a later read that ends well lifts one.
        static inline std::map<std::string, std::uint64_t> fences;
        static inline bool          fenceOverflow = false;
    };
}
