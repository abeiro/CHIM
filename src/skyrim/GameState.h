// Load and menu state of the running game, used to fence captures, turns and the
// local game context, plus the menu policy that blocks the chat panel and voiced
// playback. One instance is created at plugin load and never destroyed.

#pragma once

#include "requests.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace chim {
    // Load and menu state. Written only on the game thread (SKSE messages and
    // UI/cell event sinks); read by the workers and by game-thread tasks. The
    // generation changes on every load or new game, so a capture scheduled
    // before a load cannot report the next game's state.
    class GameState {
    public:
        // Any thread: the current load generation.
        [[nodiscard]] std::uint32_t loadGeneration() const { return memberLoadGeneration.load(); }

        // Any thread: true while a game is loaded (after a successful load or a new game).
        [[nodiscard]] bool gameLoaded() const { return memberGameLoaded.load(); }

        // Any thread: true with a loaded game and neither the Main Menu nor a loading screen open.
        [[nodiscard]] bool contextReady() const {
            return memberGameLoaded.load() && !memberMainMenuOpen.load() && !memberLoadingMenuOpen.load();
        }

        // Atomics only. The generation is read before the loaded flag: a load
        // start clears the flag before incrementing and a new game increments
        // before setting it, so a snapshot can never pair a new generation with
        // a stale "loaded", and any later load changes the generation.
        [[nodiscard]] LoadContext loadContext() const;

        // Game thread: records whether the Main Menu is open.
        void setMainMenuOpen(bool argOpen) { memberMainMenuOpen = argOpen; }

        // Game thread: records whether a loading screen is open.
        void setLoadingMenuOpen(bool argOpen) { memberLoadingMenuOpen = argOpen; }

        // Game thread, at kPreLoadGame: clears the loaded flag, then moves the generation.
        void beginLoad();

        // Game thread, at kPostLoadGame: the game is loaded when the load succeeded.
        void finishLoad(bool argSuccess) { memberGameLoaded = argSuccess; }

        // Game thread, at kNewGame: moves the generation, then sets the loaded flag.
        void beginNewGame();

        // Game thread only: records argCell as the player's cell. True when it differs
        // from the cell recorded before.
        bool enterCell(RE::FormID argCell);

        // Game thread: true while the Main Menu or a loading screen is open, or when the UI is not available.
        [[nodiscard]] static bool menusBlock();

        // Game thread: true when a menu that blocks the chat panel is open, or when the UI is not available.
        [[nodiscard]] static bool blockingMenuOpen();

        // True when argMenu is one of the menus that block the chat panel and voiced playback.
        [[nodiscard]] static bool isBlockingMenu(std::string_view argMenu);

        // The position of argMenu in the blocking-menu list, or BLOCKING_MENU_COUNT when it
        // does not block. Lets the status bar track each open blocking menu separately.
        [[nodiscard]] static std::size_t blockingMenuIndex(std::string_view argMenu);

    private:
        // Menus that block opening the panel and close it when they open. The
        // focus and cursor menus PrismaUI uses for this panel are not listed.
        static constexpr std::array<std::string_view, 25> CHAT_BLOCKING_MENUS = {
            "Main Menu", "Loading Menu", "Console", "Console Native UI Menu", "Dialogue Menu", "InventoryMenu", "ContainerMenu",
            "BarterMenu", "GiftMenu", "MagicMenu", "MapMenu", "StatsMenu", "TweenMenu", "Journal Menu", "FavoritesMenu", "Book Menu",
            "Lockpicking Menu", "Sleep/Wait Menu", "Training Menu", "Crafting Menu", "LevelUp Menu", "MessageBoxMenu", "RaceSex Menu",
            "Tutorial Menu", "Credits Menu"
        };

    public:
        // Number of blocking menus; also the "not blocking" result of blockingMenuIndex().
        static constexpr std::size_t BLOCKING_MENU_COUNT = CHAT_BLOCKING_MENUS.size();

    private:
        std::atomic<std::uint32_t> memberLoadGeneration{ 0 };
        std::atomic<bool>          memberGameLoaded{ false };
        std::atomic<bool>          memberMainMenuOpen{ false };
        std::atomic<bool>          memberLoadingMenuOpen{ false };
        RE::FormID                 memberLastCell = 0;  // game thread only
    };
}
