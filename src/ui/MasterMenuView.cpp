// CHIM menu. See MasterMenuView.h. Built like ChatView and UtilitiesView: the PrismaUI SDK header
// needs <Windows.h> with the Unicode API, so it is only included here.

#include "ui/MasterMenuView.h"

#include "core/BuildInfo.h"
#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "ui/ChatView.h"
#include "ui/HistoryView.h"
#include "ui/InteractView.h"
#include "ui/NpcView.h"
#include "ui/BackgroundLifeView.h"
#include "ui/BrowserView.h"
#include "ui/StatusHudView.h"
#include "ui/ConfirmationView.h"
#include "ui/SettingsView.h"
#include "core/Config.h"
#include "ui/ConfigManagerView.h"
#include "ui/UtilitiesView.h"
#include "ui/ViewSupport.h"

#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>

#include "ui/PrismaUI_API.h"

#include <nlohmann/json.hpp>
#include <format>
#include <string_view>
#include <utility>

namespace chim {
    namespace {
        // The SDK stays confined to this file; the header stores only its opaque pointer.
        PRISMA_UI_API::IVPrismaUI1* api(void* argPrisma) {
            return static_cast<PRISMA_UI_API::IVPrismaUI1*>(argPrisma);
        }
    }

    void MasterMenuView::init() {
        // The key is listened to even without PrismaUI, so pressing it can say why nothing opens, and even
        // without a key, since the MCM can bind [Menu] ToggleKey while the game runs.
        ViewSupport::listenForKeys([](std::uint32_t argKey) {
            if (const auto toggleKey = Config::key(Hotkey::MenuToggle); toggleKey != 0 && argKey == toggleKey) {
                toggleFromKey();
            }
        });
        prisma = PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1);
        if (!prisma) {
            spdlog::warn("master_menu_disabled reason=prisma_missing");
            return;
        }
        view = api(prisma)->CreateView(VIEW_PATH, [](PrismaView) {
            // Counted here, not on the game thread, so the old page is refused from this moment on.
            const auto generation = latestDomGeneration.fetch_add(1) + 1;
            ViewSupport::onGameThread([generation]() { onDomReady(generation); });
        });
        if (!view || !api(prisma)->IsValid(view)) {
            spdlog::error("master_menu_disabled reason=view_create_failed path={}", VIEW_PATH);
            view = 0;
            return;
        }
        api(prisma)->Hide(view);
        api(prisma)->RegisterJSListener(view, COMMAND_FUNCTION, [](const char* argJson) {
            // The game being played and the page load are noted now, so a click that waits across a
            // game load or a page load is refused. The text is copied: the page's string is not ours.
            const auto originEpoch = LoadEpoch::current();
            const auto generation = latestDomGeneration.load();
            auto json = Text::from(argJson);
            if (json.size() > MAX_COMMAND_LENGTH) {
                spdlog::warn("master_menu_command_ignored reason=too_long");
                return;
            }
            ViewSupport::onGameThread([json = std::move(json), originEpoch, generation]() { onCommand(json, originEpoch, generation); });
        });
        spdlog::info("master_menu_view_created path={}", VIEW_PATH);
    }

    void MasterMenuView::onDomReady(std::uint64_t argGeneration) {
        // Only the newest reported load is taken in. A menu left open over a reloaded page is closed to
        // give the keyboard back, and the new opening number retires every click of the previous page.
        if (argGeneration <= domGeneration || argGeneration != latestDomGeneration.load()) {
            return;
        }
        pageCompatible = false;
        pageChecked = false;
        domGeneration = argGeneration;
        if (isOpen) {
            close();
        } else {
            ++openingSequence;
        }
        // As for the chat, a page from another CHIM version is never focused: it could not be closed.
        // PrismaUI's callback cannot carry data, so the script echoes this load's generation ("1/3").
        const auto script = std::string(PAGE_CHECK_SCRIPT) + " + '/" + std::to_string(domGeneration) + "'";
        api(prisma)->Invoke(view, script.c_str(), [](const char* argResult) {
            ViewSupport::onGameThread([result = Text::from(argResult)]() {
                // The result may come back as plain text or as a JSON string.
                std::string_view answer = result;
                if (answer.size() >= 2 && answer.front() == '"' && answer.back() == '"') {
                    answer = answer.substr(1, answer.size() - 2);
                }
                const auto expected = "/" + std::to_string(domGeneration);
                if (!answer.ends_with(expected) || domGeneration != latestDomGeneration.load()) {
                    return;
                }
                pageCompatible = answer.substr(0, answer.size() - expected.size()) == PAGE_VERSION;
                pageChecked = true;
                if (!pageCompatible) {
                    spdlog::error("master_menu_disabled reason=page_version_mismatch expected={} found={}", PAGE_VERSION, result);
                }
            });
        });
    }

    void MasterMenuView::toggleFromKey() {
        // An open menu owns the keyboard, so the key closes it. Otherwise it opens only while the player
        // is playing: the checks in openFromWindow() refuse a game menu, a pause or another focused view.
        if (isOpen) {
            close();
            return;
        }
        openFromWindow();
    }

    void MasterMenuView::openFromWindow() {
        // From a title, the caller gave up its own focus a moment ago, so the keyboard is free; from the
        // key, nothing had it. The game pauses while the menu is open, as with the chat. Any early return
        // leaves the game running.
        if (isOpen) {
            return;
        }
        if (!prisma || !view) {
            RE::DebugNotification("The CHIM menu needs PrismaUI.", nullptr, false);
            return;
        }
        if (!pageChecked || domGeneration != latestDomGeneration.load()) {
            RE::DebugNotification("The CHIM menu is still loading.", nullptr, false);
            return;
        }
        if (!pageCompatible) {
            RE::DebugNotification("CHIM menu files are outdated: reinstall PrismaUI/views/CHIM4 from this CHIM version.", nullptr, false);
            return;
        }
        auto* ui = RE::UI::GetSingleton();
        if (ViewSupport::isGameMenuBlocking() || (ui && ui->GameIsPaused()) || api(prisma)->HasAnyActiveFocus()) {
            return;
        }
        ++openingSequence;
        openEpoch = LoadEpoch::current();
        sendState();
        api(prisma)->Show(view);
        if (!api(prisma)->Focus(view, true, false)) {
            close();
            spdlog::warn("master_menu_open_failed reason=focus_refused");
            return;
        }
        isOpen = true;
    }

    bool MasterMenuView::releaseFocus() {
        // The window that takes over focuses itself right after; if it cannot, the game simply goes on.
        if (!isOpen) {
            return false;
        }
        const bool owned = prisma && view && api(prisma)->HasFocus(view) &&
            openEpoch == LoadEpoch::current() && !ViewSupport::isGameMenuBlocking();
        close();
        return owned;
    }

    void MasterMenuView::onGameEnding() {
        // No child is opened when its game ends; closing also retires the opening receipt.
        if (isOpen) {
            close();
        }
    }

    void MasterMenuView::close() {
        // Also used when focus was refused or the page reloaded, so it never assumes the menu is open.
        // The new opening number makes every click still on its way from the closed menu a stale one.
        if (prisma && view) {
            api(prisma)->Unfocus(view);
            api(prisma)->Hide(view);
        }
        isOpen = false;
        ++openingSequence;
    }

    void MasterMenuView::sendState() {
        // Plain values only; the page shows them as text and attributes, never as markup. The version is
        // the one the CHIM MCM shows: the SKSE plugin version and the commit it was built from.
        const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
        const auto version = std::format("{} ({})", plugin ? plugin->GetVersion().string(".") : std::string("unknown"), BuildInfo::BUILD_COMMIT);
        const auto json = nlohmann::json{{"opening", std::to_string(openingSequence)},
            {"contextVisible", ChatView::isContextVisible()},
            {"overlayVisible", StatusHudView::isOverlayVisible()},
            {"statusVisible", StatusHudView::isStatusVisible()},
            {"npcViewVisible", NpcView::isVisible()},
            {"npcViewProfileVisible", NpcView::isProfileShown()},
            {"version", version}}
                              .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        api(prisma)->InteropCall(view, SET_STATE_FUNCTION, json.c_str());
    }

    void MasterMenuView::onCommand(const std::string& argJson, std::uint64_t argOriginEpoch, std::uint64_t argGeneration) {
        // Commands are data from the page: malformed ones, and those of an earlier opening or page, are
        // logged and ignored without any effect. Only an open menu acts, so a late second click can
        // never reopen a window after the first one already handed the keyboard over.
        const auto command = nlohmann::json::parse(argJson, nullptr, false);
        if (!command.is_object()) {
            spdlog::warn("master_menu_command_ignored reason=not_json");
            return;
        }
        // Treat missing or non-string fields as malformed, without JSON conversion exceptions.
        const auto readText = [&command](const char* argKey) {
            const auto found = command.find(argKey);
            return found != command.end() && found->is_string() ? found->get<std::string>() : std::string();
        };
        const auto action = readText("action");
        if (argGeneration != domGeneration || argGeneration != latestDomGeneration.load()) {
            spdlog::info("master_menu_command_ignored reason=other_page");
            return;
        }
        if (!isOpen || readText("opening") != std::to_string(openingSequence)) {
            spdlog::info("master_menu_command_ignored reason=earlier_opening");
            return;
        }
        if (action == "close") {
            close();
        } else if (!api(prisma)->HasFocus(view) || ViewSupport::isGameMenuBlocking()) {
            // A visible flag is not proof that this menu still owns input.
            close();
        } else if (argOriginEpoch != openEpoch || LoadEpoch::current() != openEpoch) {
            // A menu opened in another game only closes: its buttons never act on the new one.
            spdlog::info("master_menu_command_refused reason=other_game");
            close();
        } else if (action == "chat") {
            ChatView::openFromMenu();
        } else if (action == "utilities") {
            UtilitiesView::openFromMenu();
        } else if (action == "history") {
            HistoryView::openFromMenu();
        } else if (action == "npcView") {
            NpcView::toggleFromMenu();
        } else if (action == "browserHome") {
            BrowserView::openFromMenu(BrowserView::Page::HOME);
        } else if (action == "requestLogs") {
            BrowserView::openFromMenu(BrowserView::Page::REQUEST_LOGS);
        } else if (action == "diaries") {
            BrowserView::openFromMenu(BrowserView::Page::DIARIES);
        } else if (action == "backgroundLife") {
            BackgroundLifeView::openFromMenu();
        } else if (action == "questManager") {
            BrowserView::openFromMenu(BrowserView::Page::QUEST_MANAGER);
        } else if (action == "overlay") {
            StatusHudView::toggleOverlayFromMenu();
        } else if (action == "statusHud") {
            StatusHudView::toggleStatusFromMenu();
        } else if (action == "actions") {
            SettingsView::openFromMenu();
        } else if (action == "interact") {
            if (releaseFocus()) {
                InteractView::openFromCurrentCrosshair();
            }
        } else if (action == "settings") {
            ConfigManagerView::openFromMenu();
        } else if (action == "context") {
            // Only the passive viewer is shown or hidden; the menu stays open and shows the new state.
            ChatView::setContextVisible(!ChatView::isContextVisible());
            sendState();
        } else if (action == "npcViewProfile") {
            // Folds or unfolds Terminator View's Profile & LLMs group; the menu stays open, as above.
            NpcView::setProfileShown(!NpcView::isProfileShown());
            sendState();
        } else {
            spdlog::warn("master_menu_command_ignored reason=unknown_action");
        }
    }
}
