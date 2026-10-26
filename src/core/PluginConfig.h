// Plugin settings read from chim.ini: the notification WebSocket URL, the optional
// HTTP API base, the chat/menu keys, an optional unbound push-to-talk key and closed local appearance settings. It has no CommonLibSSE or game
// dependency, so the same reader can be checked outside Skyrim.

#pragma once

#include "transport.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <optional>

namespace chim {
    // A bounded startup binding snapshot; invalid input is never copied to logs or UI.
    struct ControlBinding {
        std::optional<std::int32_t> configured;
        std::uint32_t effective = 0;
        bool fromIni = false;
        enum class Reason { BOUND, UNBOUND, INVALID, COLLISION };
        Reason reason = Reason::BOUND;
    };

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

        // Appearance is startup-only and never changes input, routing or saved server settings.
        std::string appearanceTheme = "chim";
        std::uint32_t surfaceOpacity = 100;
        bool appearanceThemeConfigured = false;
        bool appearanceOpacityConfigured = false;
        bool appearanceThemeInvalid = false;
        bool appearanceOpacityInvalid = false;

        // Closed presentation metadata shared by all four existing Prisma views.
        std::string appearanceJson() const;

        std::string   url = DEFAULT_URL;
        std::string   apiUrl;  // empty: derived from url
        std::string   editorUrl; // empty: Browser unavailable; never derived from transport URLs
        bool          progressiveVoice = false; // enable only with the S40 server/migration installed
        std::uint32_t chatKey = DEFAULT_CHAT_KEY;
        std::uint32_t menuKey = DEFAULT_MENU_KEY;  // MENU_KEY_DISABLED when it equals chatKey

        std::uint32_t voiceKey = 0; // deliberate PTT is unbound until explicitly configured
        ControlBinding voiceBinding{0, 0, false, ControlBinding::Reason::UNBOUND};

        ControlBinding manualActivationBinding{0, 0, false, ControlBinding::Reason::UNBOUND};
        bool openMicEnabled = false;
        double openMicThreshold = 0; // unset disables AUTO, never an active sensitivity default
        std::uint32_t openMicEndDelayMs = 0;
        ControlBinding openMicMuteBinding{0, 0, false, ControlBinding::Reason::UNBOUND};

        ControlBinding chatBinding{66, DEFAULT_CHAT_KEY};
        ControlBinding menuBinding{67, DEFAULT_MENU_KEY};

        // Reads Url, ApiUrl and optional EditorUrl from [Connection], and ToggleKey from the
        // [Chat], [Menu], [Voice] and [ManualActivation] sections, plus local [OpenMic] permission/tuning/mute.
        // [Appearance] accepts only a closed Theme and bounded SurfaceOpacity; explicit invalid values use defaults independently.
        // Only those keys are
        // recognised; omitted keys keep defaults, explicit 0/-1 unbind, invalid values disable. A menu
        // key equal to the chat key disables the menu and keeps the chat key. The outcome
        // is written to argLog as config_loaded, config_default or config_ignored.
        static PluginConfig load(const std::filesystem::path& argPath, Log& argLog);

    private:
        // Strict decimal keyboard code 1..255, 0/-1 unbound, or no value for invalid input.
        static std::optional<std::int32_t> keyCode(const std::string& argValue);

        // Removes leading and trailing spaces, tabs and line breaks.
        static std::string trim(const std::string& argText);

        // ASCII lower-case copy, used for case-insensitive section and key names.
        static std::string lower(std::string argText);
    };
}
