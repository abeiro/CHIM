// Load and menu state and the blocking-menu policy (see GameState.h).

#include "skyrim/GameState.h"

#include <algorithm>

namespace chim {
    // Generation first, then the loaded flag (see the header for why the order matters).
    LoadContext GameState::loadContext() const {
        LoadContext context;
        context.generation = memberLoadGeneration.load();
        context.loaded = memberGameLoaded.load();
        return context;
    }

    // The flag is cleared before the increment, so no reader pairs the new generation with "loaded".
    void GameState::beginLoad() {
        memberGameLoaded = false;
        ++memberLoadGeneration;
    }

    // The increment comes before the flag, so no reader pairs "loaded" with the old generation.
    void GameState::beginNewGame() {
        ++memberLoadGeneration;
        memberGameLoaded = true;
    }

    // An unchanged cell leaves the recorded cell as it is and returns false.
    bool GameState::enterCell(RE::FormID argCell) {
        if (argCell == memberLastCell) {
            return false;
        }
        memberLastCell = argCell;
        return true;
    }

    // A missing UI counts as blocking.
    bool GameState::menusBlock() {
        auto* ui = RE::UI::GetSingleton();
        return !ui || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
    }

    // A missing UI counts as blocking; otherwise any open listed menu blocks.
    bool GameState::blockingMenuOpen() {
        auto* ui = RE::UI::GetSingleton();
        if (!ui) {
            return true;
        }
        return std::ranges::any_of(CHAT_BLOCKING_MENUS, [ui](std::string_view argMenu) { return ui->IsMenuOpen(argMenu); });
    }

    // Exact, case-sensitive match against the engine's menu names.
    bool GameState::isBlockingMenu(std::string_view argMenu) {
        return std::ranges::find(CHAT_BLOCKING_MENUS, argMenu) != CHAT_BLOCKING_MENUS.end();
    }

    // Exact, case-sensitive match; the index is stable for the process.
    std::size_t GameState::blockingMenuIndex(std::string_view argMenu) {
        return static_cast<std::size_t>(std::ranges::find(CHAT_BLOCKING_MENUS, argMenu) - CHAT_BLOCKING_MENUS.begin());
    }
}
