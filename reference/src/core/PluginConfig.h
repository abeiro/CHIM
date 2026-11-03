// Plugin settings read from chim.ini: the one server address in [Connection] and the endpoints
// resolved from it, the chat key, the optional menu and push-to-talk keys (both unbound by default) and closed local appearance settings. It has no CommonLibSSE or game
// dependency, so the same reader can be checked outside Skyrim. Values changed in the CHIM SkyUI menu (MCM Helper's
// user settings file) are read once afterwards for the four startup keys and appearance only; neither file is ever written.

#pragma once

#include "transport.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <optional>

namespace chim {
    // Where a startup value came from: the built-in default, chim.ini, or a value changed in the CHIM SkyUI menu.
    enum class SettingSource { DEFAULT, INI, MCM };

    // A bounded startup binding snapshot; invalid input is never copied to logs or UI.
    struct ControlBinding {
        std::optional<std::int32_t> configured;
        std::uint32_t effective = 0;
        SettingSource source = SettingSource::DEFAULT;
        enum class Reason { BOUND, UNBOUND, INVALID, COLLISION };
        Reason reason = Reason::BOUND;
    };

    // Holds the settings the plugin needs at startup and reads them from chim.ini.
    class PluginConfig {
    public:
        // Relative to the Skyrim folder, which is the game's working directory.
        static constexpr auto DEFAULT_INI_PATH = "Data/SKSE/Plugins/chim.ini";
        // MCM Helper writes a value here only after it is changed in the CHIM menu. Read once at startup, never written.
        static constexpr auto MCM_SETTINGS_PATH = "Data/MCM/Settings/CHIM.ini";
        // Used only when Url is absent. An explicit Url that is blank or cannot be used disables the connection instead.
        static constexpr auto DEFAULT_URL = "http://127.0.0.1/";
        // F8. The chat panel toggles on this DirectInput key code.
        static constexpr std::uint32_t DEFAULT_CHAT_KEY = 66;
        // Unbound: F9 (67) is Skyrim's Quickload, so the master menu has no default key and opens
        // from the chat panel's Menu button. An explicit [Menu] ToggleKey still binds it.
        static constexpr std::uint32_t DEFAULT_MENU_KEY = 0;
        // A menu key of 0 means the master menu has no key; it can still open from the chat panel.
        static constexpr std::uint32_t MENU_KEY_DISABLED = 0;

        // Appearance is startup-only and never changes input, routing or saved server settings.
        std::string appearanceTheme = "chim";
        std::uint32_t surfaceOpacity = 100;
        SettingSource appearanceThemeSource = SettingSource::DEFAULT;
        SettingSource appearanceOpacitySource = SettingSource::DEFAULT;
        bool appearanceThemeInvalid = false;
        bool appearanceOpacityInvalid = false;

        // Closed presentation metadata shared by all four existing Prisma views.
        std::string appearanceJson() const;

        // Fixed lower-case label for a value's origin, used by the Prisma views: "default", "ini" or "mcm".
        // Defined here because the menu messages are also built into chim_probe, which does not compile this reader.
        static const char* sourceName(SettingSource argSource) {
            if (argSource == SettingSource::MCM) {
                return "mcm";
            }
            return argSource == SettingSource::INI ? "ini" : "default";
        }

        // Endpoints resolved once by load() from [Connection]. They are all set or all empty; empty means the
        // connection was refused and nothing falls back to another address. None of them is ever written to a log.
        std::string   webSocketUrl;
        std::string   apiBase;   // no trailing slash; "/api/v1/..." routes are joined below it
        std::string   editorUrl; // full Browser destination, "<base>/editor/"
        bool          progressiveVoice = false; // enable only with the S40 server/migration installed
        std::uint32_t chatKey = DEFAULT_CHAT_KEY;
        std::uint32_t menuKey = DEFAULT_MENU_KEY;  // MENU_KEY_DISABLED when it equals chatKey

        std::uint32_t voiceKey = 0; // deliberate PTT is unbound until explicitly configured
        ControlBinding voiceBinding{0, 0, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};

        ControlBinding manualActivationBinding{0, 0, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};
        bool openMicEnabled = false;
        double openMicThreshold = 0; // unset disables AUTO, never an active sensitivity default
        std::uint32_t openMicEndDelayMs = 0;
        ControlBinding openMicMuteBinding{0, 0, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};

        ControlBinding chatBinding{66, DEFAULT_CHAT_KEY};
        ControlBinding menuBinding{0, DEFAULT_MENU_KEY, SettingSource::DEFAULT, ControlBinding::Reason::UNBOUND};

        // Reads Url and the older ApiUrl/EditorUrl from [Connection] (see resolveConnection), and ToggleKey from the
        // [Chat], [Menu], [Voice] and [ManualActivation] sections, plus local [OpenMic] permission/tuning/mute.
        // [Appearance] accepts only a closed Theme and bounded SurfaceOpacity; explicit invalid values use defaults independently.
        // Only those keys are
        // recognised; omitted keys keep defaults, explicit 0/-1 unbind, invalid values disable. A menu
        // key equal to the chat key unbinds the menu key and keeps the chat key. The outcome
        // is written to argLog as config_loaded, config_default or config_ignored.
        // argMcmPath is then read for the four ToggleKeys, Theme and SurfaceOpacity only (see applyMcmSettings),
        // and the key collision checks run once on the combined result.
        static PluginConfig load(const std::filesystem::path& argPath, Log& argLog,
            const std::filesystem::path& argMcmPath = MCM_SETTINGS_PATH);

    private:
        // The raw [Connection] values, kept only until they are resolved. A missing Url is nullopt and a blank
        // one is an empty string; a blank ApiUrl or EditorUrl counts as absent.
        struct ConnectionInput {
            std::optional<std::string> url;
            std::string                apiUrl;
            std::string                editorUrl;
        };

        // Applies the closed set of values MCM Helper stored after the player changed them in the CHIM menu:
        // [Controls] iChatKey, iMenuKey, iVoiceKey, iManualActivationKey and [Appearance] iTheme, iSurfaceOpacity.
        // A key present there replaces the chim.ini value; a missing file or key leaves chim.ini in charge.
        // Invalid values follow the chim.ini rules and are logged without the value.
        void applyMcmSettings(const std::filesystem::path& argPath, Log& argLog);

        // Stores one explicit ToggleKey value from either file; an invalid value disables only that action.
        static void setBinding(ControlBinding& argBinding, const std::string& argValue, SettingSource argSource);

        // Closed theme name or bounded opacity text; an invalid explicit value falls back to the default and is marked.
        void setTheme(const std::string& argName, SettingSource argSource);
        void setSurfaceOpacity(const std::string& argValue, SettingSource argSource);

        // Splits one INI line. Updates argSection for a [section] line and returns true only for a key=value line,
        // with a lower-case key and trimmed value. Comments and blank lines return false.
        static bool readIniLine(const std::string& argLine, std::string& argSection, std::string& argKey, std::string& argValue);

        // Turns the [Connection] values into the three endpoints, or clears all of them. Url is the one
        // authoritative base; an older ApiUrl or EditorUrl must name the same base or the connection is refused.
        // Logs carry fixed reason codes, never addresses.
        void resolveConnection(const ConnectionInput& argInput, Log& argLog);

        // True when argLegacy names the same base as argBase: an http base for ApiUrl, or for EditorUrl a base
        // optionally followed by the old "/characters" page or "/editor". Sets argProblem for a malformed value.
        static bool sameBase(const std::string& argLegacy, const std::string& argBase, bool argEditor, std::string& argProblem);

        // Strict decimal keyboard code 1..255, 0/-1 unbound, or no value for invalid input.
        static std::optional<std::int32_t> keyCode(const std::string& argValue);

        // Removes leading and trailing spaces, tabs and line breaks.
        static std::string trim(const std::string& argText);

        // ASCII lower-case copy, used for case-insensitive section and key names.
        static std::string lower(std::string argText);
    };
}
