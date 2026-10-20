// Plugin settings read from chim.ini: the notification WebSocket URL, the optional
// HTTP API base and the chat panel toggle key. It has no CommonLibSSE or game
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

        std::string   url = DEFAULT_URL;
        std::string   apiUrl;  // empty: derived from url
        std::uint32_t chatKey = DEFAULT_CHAT_KEY;

        // Reads Url and ApiUrl from the [Connection] section and ToggleKey from the
        // [Chat] section of the INI file at argPath. Only those keys are recognised;
        // a missing file, key or invalid key code keeps the defaults. The outcome is
        // written to argLog as config_loaded, config_default or config_ignored.
        static PluginConfig load(const std::filesystem::path& argPath, Log& argLog);

    private:
        // Removes leading and trailing spaces, tabs and line breaks.
        static std::string trim(const std::string& argText);

        // ASCII lower-case copy, used for case-insensitive section and key names.
        static std::string lower(std::string argText);
    };
}
