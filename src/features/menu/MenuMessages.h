// The master menu page's messages that do not touch the game: parsing the page's
// commands and writing the complete snapshot the page renders. It has no CommonLibSSE
// or game dependency, so it is part of chim_transport and can be checked outside Skyrim.

#pragma once

#include "chat.h"
#include "core/PluginConfig.h"
#include "features/menu/BrowserShortcut.h"
#include "features/history/ConversationHistory.h"
#include "features/diary/Diary.h"
#include "features/learned/Learned.h"
#include "features/npc/NpcDetails.h"
#include "features/settings/PrismaSettings.h"

#include <cstddef>
#include <cstdint>
#include <deque>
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

    // Complete snapshot sent to window.chim4MenuRender. session is 0 while the menu is
    // closed; the page ignores a snapshot whose revision is not newer than the last one.
    // recent holds the recent conversation captured when the menu opened, already
    // bounded by RecentConversation; recentTruncated says older lines did not fit.
    // recentDeferred (written only when true) says this visible session's unchanged Recent was
    // left out so a ready History page fits MAX_RENDER_BYTES; recent is then empty and the page
    // keeps the Recent it already accepted in this session instead of clearing it.
    // npc is the NPC Details subpage: the target captured at opening and the newest answer.
    // settings is the Settings subpage and history the Conversation History subpage. At most
    // one of npc.details, settings.settings and history.page is filled: requesting one
    // feature clears the others' answers (see MasterMenu). statusBarAvailable is false when the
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
        ControlBinding       menuBinding{0, 0, false, ControlBinding::Reason::UNBOUND};
        ControlBinding       voiceBinding{0, 0, false, ControlBinding::Reason::UNBOUND};
        ControlBinding       manualActivationBinding{0, 0, false, ControlBinding::Reason::UNBOUND};
        bool                 activationEntry = false; // native opening route, not a page command or preference
        std::deque<ChatLine> recent;
        bool                 recentTruncated = false;
        bool                 recentDeferred = false;
        NpcPageView          npc;
        SettingsPageView     settings;
        HistoryPageView      history;
        DiaryPageView        diary;
        LearnedPageView      learned;
        bool                 statusBarAvailable = false;
        bool                 statusBarEnabled = false;
        bool                 miniHudAvailable = false;
        bool                 miniHudEnabled = false;
    };

    // Reads page commands and writes page snapshots. Holds no state.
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
    };
}
