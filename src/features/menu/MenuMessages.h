// The master menu's model that does not touch the game: parsing the page's commands,
// the page answers of one menu session, the worker requests and page cursors derived
// from them, and the complete snapshot the page renders. It has no CommonLibSSE or game
// dependency, so it is part of chim_transport and can be checked outside Skyrim.

#pragma once

#include "chat.h"
#include "context.h"
#include "core/PluginConfig.h"
#include "features/chat/RecentConversation.h"
#include "features/menu/BrowserShortcut.h"
#include "features/history/ConversationHistory.h"
#include "features/diary/Diary.h"
#include "features/learned/Learned.h"
#include "features/npc/NpcDetails.h"
#include "features/settings/PrismaSettings.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

namespace chim {
    // The commands the menu page can send.
    enum class MenuAction {
        INVALID,
        OPEN_CHAT,
        OPEN_NARRATORS,
        OPEN_BROWSER, // native-owned editor destination; no URL from the page
        CLOSE,
        NPC_CUSTOM_SAVE,  // explicit text with session/details correlation; identity stays native-owned
        NPC_DETAILS,  // fetch the saved details of the target captured at opening
        NPC_ACTIVATION_REFRESH,  // read current-load status without discovery
        NPC_ACTIVATION_SET,      // save an allowlisted preference with native-held identity/revision
        NARRATION_SAVE,
        SETTINGS_BACK,
        SETTINGS,        // read the effective settings, for the target captured at opening when there is one
        LEARNED_NEWEST,
        LEARNED_OLDER,
        LEARNED_REFRESH,
        LEARNED_BACK,
        DIARY_NEWEST,
        DIARY_OLDER,
        DIARY_REFRESH,
        DIARY_BACK,
        HISTORY_NEWEST,  // read the newest Conversation History page for the target captured at opening
        HISTORY_OLDER,   // replace the shown History page with the next older one (native holds the cursor)
        HISTORY_RETRY,   // repeat the last History request with the same cursor
        STATUS_BAR,      // switch the status bar on or off for this game process
        MINIHUD,         // switch the MiniHUD on or off for this game process (switching on captures once)
        MINIHUD_REFRESH  // capture the MiniHUD's nearby people again while it is on
    };

    // One page command: {"action":"open_chat"|"close"|"npc_details"|"settings"|"history_newest"|
    // "history_older"|"history_retry"|"status_bar"|"minihud"|"minihud_refresh","session":N}. The
    // caller checks the session. npc_activation_set additionally carries preference only;
    // npc_activation_refresh carries no additional fields.
    struct MenuCommand {
        MenuAction    action = MenuAction::INVALID;
        std::uint64_t session = 0;
        std::optional<std::string> preference;
        std::string custom;
        std::uint64_t detailsRequest = 0;
        std::uint64_t settingsRequest = 0;
        std::string narrationMode;
    };

    // The page answers of one menu session. MasterMenu holds the only instance and uses it on
    // the game thread; each snapshot carries a copy. npc is the NPC Details subpage (the
    // target captured at opening and the newest answer), settings the Settings subpage,
    // history the Conversation History subpage, diary and learned the read-only pages.
    // historyBefore is the cursor of the newest History request (none for the newest page)
    // and learnedParent the Details request the Learned view was opened from; neither is sent.
    struct MenuPages {
        NpcPageView                  npc;
        SettingsPageView             settings;
        HistoryPageView              history;
        DiaryPageView                diary;
        LearnedPageView              learned;
        std::optional<std::uint64_t> historyBefore;
        std::uint64_t                learnedParent = 0;
    };

    // The page a Learned, Diary or History command asks for. refused is set when the shown
    // page offers no such step; the command then only renders the page on screen again.
    struct MenuPageCursor {
        bool                         refused = false;
        std::optional<std::string>   before;         // Learned and Diary cursor
        std::optional<std::uint64_t> historyBefore;  // History cursor
        std::optional<std::uint64_t> revision;       // Learned and Diary revision the cursor belongs to
        std::optional<std::uint64_t> epoch;          // Learned epoch the cursor belongs to
        std::uint32_t                pageIndex = 1;
    };

    // Complete snapshot sent to window.chim4MenuRender. session is 0 while the menu is
    // closed; the page ignores a snapshot whose revision is not newer than the last one.
    // recent holds the recent conversation captured when the menu opened, already
    // bounded by RecentConversation; recentTruncated says older lines did not fit.
    // recentDeferred (written only when true) says this visible session's unchanged Recent was
    // left out so a ready History page fits MAX_RENDER_BYTES; recent is then empty and the page
    // keeps the Recent it already accepted in this session instead of clearing it.
    // pages is the session's page answers (see MenuPages). At most one of npc.details,
    // settings.settings and history.page is filled: requesting one feature clears the
    // others' answers (see MasterMenu). statusBarAvailable is false when the
    // status view could not be created or loaded; statusBarEnabled is the player's switch.
    // miniHudAvailable and miniHudEnabled say the same for the MiniHUD.
    struct MenuView {
        std::uint64_t        revision = 0;
        std::uint64_t        session = 0;
        bool                 visible = false;
        std::string          version;
        std::string          message;
        bool                 canOpenChat = false;
        std::string          browser = "not_configured";
        ControlBinding       chatBinding{66, 66};
        ControlBinding       menuBinding{0, 0, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};
        ControlBinding       voiceBinding{0, 0, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};
        ControlBinding       manualActivationBinding{0, 0, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};
        bool                 activationEntry = false; // native opening route, not a page command or preference
        std::deque<ChatLine> recent;
        bool                 recentTruncated = false;
        bool                 recentDeferred = false;
        MenuPages            pages;
        bool                 statusBarAvailable = false;
        bool                 statusBarEnabled = false;
        bool                 miniHudAvailable = false;
        bool                 miniHudEnabled = false;
    };

    // One snapshot's JSON after fitting it under MenuMessages::MAX_RENDER_BYTES.
    struct MenuRender {
        std::string json;                // empty when even the snapshot without answers does not fit
        std::size_t fullBytes = 0;       // size of the first, unfitted snapshot
        std::size_t oversizedBytes = 0;  // size that made the answers drop, or 0 when none dropped
        bool        recentDeferred = false;  // Recent was left out and the snapshot then fitted
    };

    // Reads page commands, derives worker requests and page cursors from the page answers
    // and writes page snapshots. Holds no state; the caller owns the MenuPages it passes.
    class MenuMessages {
    public:
        // Size limits shared with the menu page.
        static constexpr std::size_t MAX_COMMAND_BYTES = 256;
        // A BMP code point may encode as \uXXXX (6 bytes), non-BMP as a surrogate pair (12).
        // Exact empty-text envelope excluding the two integer values, then their 16 digits and 4000*12 text bytes.
        static constexpr std::size_t MAX_CUSTOM_COMMAND_BYTES =
            sizeof("{\"action\":\"npc_custom_save\",\"session\":,\"detailsRequest\":,\"custom\":\"\"}") - 1 + 2 * 16 + 4000 * 12;
        static constexpr std::size_t MAX_VERSION_BYTES = 32;
        static constexpr std::size_t MAX_MESSAGE_BYTES = 256;
        // JavaScript-safe integer bound for session tokens and revisions.
        static constexpr std::uint64_t MAX_TOKEN = 9007199254740991ULL;
        // The page drops a snapshot longer than this (MAX_RENDER_JSON in menu.js); native
        // never sends one (see MasterMenu::render()).
        static constexpr std::size_t MAX_RENDER_BYTES = 131072;

        // Parses one page command. Anything else (other members, an unknown action,
        // oversized input, a session that is not an integer in [1, MAX_TOKEN]) is INVALID.
        static MenuCommand parseCommand(std::string_view argJson);

        // Serializes the snapshot as the JSON the page's render function reads.
        static std::string renderJson(const MenuView& argView);

        // Serializes the snapshot within MAX_RENDER_BYTES. A ready History page that overflows
        // together with Recent is first sent with Recent deferred; should the snapshot still be
        // too long, every filled answer in argPages (the caller's own copy) becomes
        // unavailable/too_large and argView is rebuilt from it with Recent from argRecent.
        static MenuRender fitSnapshot(MenuView& argView, MenuPages& argPages, const RecentSnapshot& argRecent);

        // Turns every filled answer into unavailable/too_large; requests and cursors are kept.
        static void dropOversizedAnswers(MenuPages& argPages);

        // Picks the page a Learned, Diary or History command asks for from the page on screen.
        // Older needs a ready page that offers an older cursor, so the page can never invent or
        // replay one. History Retry repeats the last cursor, except that a refused cursor
        // starts again from the newest page and a refused request or identity is not repeated.
        // Every other command asks for the newest page.
        static MenuPageCursor pageCursor(const MenuPages& argPages, MenuAction argAction);

        // Advances a generation counter that is never reset, stopping at MAX_TOKEN, and returns it.
        static std::uint64_t nextToken(std::uint64_t& argCounter) {
            argCounter = (std::min)(argCounter + 1, MAX_TOKEN);
            return argCounter;
        }

        // One worker request for the captured target, fenced to argContext and correlated by
        // argGeneration. Every NPC Details, Custom, activation, Settings, History, Diary and
        // Learned request carries these same members; the caller adds the feature's own.
        template <typename Request>
        static Request targetRequest(const ContextSnapshot& argContext, const NpcTarget& argTarget, std::uint64_t argGeneration) {
            Request request;
            request.instanceId = argContext.instanceId;
            request.clientId = argContext.clientId;
            request.contextRevision = argContext.revision;
            request.loadGeneration = argContext.loadGeneration;
            request.rid = argTarget.rid;
            request.provenance = argTarget.provenance;
            request.requestGeneration = argGeneration;
            return request;
        }
    };
}
