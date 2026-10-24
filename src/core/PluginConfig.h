// Plugin settings read from chim.ini: the notification WebSocket URL, the optional
// HTTP API base and the chat panel and master menu toggle keys. It has no CommonLibSSE or game
// dependency, so the same reader can be checked outside Skyrim.

#pragma once

#include "transport.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace chim {
    // Holds the settings the plugin needs at startup and reads them from chim.ini.
    class PluginConfig {
    public:
        // Relative to the Skyrim folder, which is the game's working directory.
        static constexpr auto DEFAULT_INI_PATH = "Data/SKSE/Plugins/chim.ini";
        static constexpr auto DEFAULT_URL = "ws://127.0.0.1/ws";
        // F8. The chat panel toggles on this DirectInput key code.
        static constexpr std::uint32_t DEFAULT_CHAT_KEY = 66;
        // F9. The master menu toggles on this DirectInput key code.
        static constexpr std::uint32_t DEFAULT_MENU_KEY = 67;
        // A menu key of 0 means the master menu is disabled.
        static constexpr std::uint32_t MENU_KEY_DISABLED = 0;

        std::string   url = DEFAULT_URL;
        std::string   apiUrl;  // empty: derived from url
        std::string   editorUrl; // empty: Browser unavailable; never derived from transport URLs
        bool          progressiveVoice = false; // enable only with the S40 server/migration installed
        std::uint32_t chatKey = DEFAULT_CHAT_KEY;
        std::uint32_t menuKey = DEFAULT_MENU_KEY;  // MENU_KEY_DISABLED when it equals chatKey

        // Reads Url, ApiUrl and optional EditorUrl from [Connection], and ToggleKey from the
        // [Chat] and [Menu] sections of the INI file at argPath. Only those keys are
        // recognised; a missing file, key or invalid key code keeps the defaults. A menu
        // key equal to the chat key disables the menu and keeps the chat key. The outcome
        // is written to argLog as config_loaded, config_default or config_ignored.
        static PluginConfig load(const std::filesystem::path& argPath, Log& argLog);

    private:
        // A DirectInput key code of one to three digits in 1-255, or 0 for anything else.
        static std::uint32_t keyCode(const std::string& argValue);

        // Removes leading and trailing spaces, tabs and line breaks.
        static std::string trim(const std::string& argText);

        // ASCII lower-case copy, used for case-insensitive section and key names.
        static std::string lower(std::string argText);
    };
}
