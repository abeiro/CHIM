// Plugin settings read once at startup from Data/SKSE/Plugins/chim.ini.

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace chim {
    // Read-only settings shared by the whole plugin. Loaded on the main thread during plugin load,
    // before any worker starts, and never written afterwards, so any thread may read it.
    class Config {
    public:
        // Relative to the Skyrim folder, which is the game's working directory.
        static constexpr auto DEFAULT_INI_PATH = "Data/SKSE/Plugins/chim.ini";
        static constexpr auto DEFAULT_API_URL = "http://127.0.0.1";
        static constexpr auto DEFAULT_SOCKET_URL = "ws://127.0.0.1/ws";
        static constexpr float DEFAULT_LISTEN_DISTANCE = 2048.0f;

        // [Connection] ApiUrl: HTTP base of the server, as http://host[:port][/path].
        std::string apiUrl = DEFAULT_API_URL;
        // [Connection] SocketUrl: WebSocket the server pushes messages through.
        std::string socketUrl = DEFAULT_SOCKET_URL;
        // [Npcs] ActorKeywords: an actor is registered when it has any of these keywords (on its
        // NPC record or race). ActorTypeNPC covers the humanoid races.
        std::vector<std::string> npcKeywords = {"ActorTypeNPC"};
        // [Npcs] Races: race editor IDs registered as well, for example DraugrRace.
        std::vector<std::string> npcRaces;
        // [Context] ListenDistance: ambient dialogue farther than this from the player (game units,
        // about 70 per metre) is not reported.
        float listenDistance = DEFAULT_LISTEN_DISTANCE;

        // Returns the shared settings. They hold defaults until load() runs.
        static Config& get();

        // Reads argPath into the shared settings. A missing file keeps the defaults; unknown
        // sections and keys are ignored. Each outcome is written to the log.
        static void load(const std::filesystem::path& argPath);

    private:
        // Removes leading and trailing spaces, tabs and line breaks.
        static std::string trim(const std::string& argText);

        // Splits a comma-separated value into trimmed, non-empty items.
        static std::vector<std::string> list(const std::string& argText);

        // ASCII lower-case copy, used for case-insensitive section and key names.
        static std::string lower(std::string argText);
    };
}
