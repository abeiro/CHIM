// Reads chim.ini into PluginConfig, then the few values changed in the CHIM SkyUI menu. The parser
// accepts only the keys the plugin uses and logs whether the settings came from a file or from the defaults.

#include "core/PluginConfig.h"

#include "core/ServerUrl.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>

namespace chim {
    // Only fixed theme names, bounded numeric opacity and fixed provenance leave the INI parser.
    // The plugin has no JSON/HTTP dependency: this serializes only fixed ASCII labels and a bounded integer, never raw INI text.
    std::string PluginConfig::appearanceJson() const {
        return std::string("{\"schema\":\"chim.appearance/1\",\"theme\":\"")
            + (appearanceTheme == "skyui_inspired" ? "skyui_inspired" : "chim")
            + "\",\"surfaceOpacity\":" + std::to_string(surfaceOpacity >= 85 && surfaceOpacity <= 100 ? surfaceOpacity : 100)
            + ",\"themeSource\":\"" + (appearanceThemeInvalid ? "invalid_default" : sourceName(appearanceThemeSource))
            + "\",\"opacitySource\":\"" + (appearanceOpacityInvalid ? "invalid_default" : sourceName(appearanceOpacitySource)) + "\"}";
    }

    // Reads chim.ini line by line, tracking the current section. Comments, unknown
    // sections and unknown keys are skipped; an explicit invalid ToggleKey disables only
    // that action. No input value is written back or copied into diagnostics. Values changed
    // in the CHIM menu are applied next, and only then are key collisions resolved, so a menu
    // key that equals the chat key still leaves the menu without a key (the chat panel can still open it).
    PluginConfig PluginConfig::load(const std::filesystem::path& argPath, Log& argLog, const std::filesystem::path& argMcmPath) {
        PluginConfig  config;
        std::ifstream file(argPath);
        const bool    iniFound = static_cast<bool>(file);
        if (!iniFound) {
            argLog.write("config_default", "reason=ini_not_found");
        }

        bool            urlSet = false;
        ConnectionInput connection;
        std::string     section;
        std::string     key;
        std::string     value;
        std::string line;
        while (iniFound && std::getline(file, line)) {
            if (!readIniLine(line, section, key, value)
                || (section != "connection" && section != "chat" && section != "menu" && section != "voice"
                && section != "manualactivation" && section != "openmic" && section != "appearance")) {
                continue;
            }
            if (section == "appearance") {
                if (key == "theme") {
                    config.setTheme(value, SettingSource::INI);
                } else if (key == "surfaceopacity") {
                    config.setSurfaceOpacity(value, SettingSource::INI);
                }
                continue;
            }
            // Read before blank values are skipped, because a blank Url must disable the connection, not select the default.
            if (section == "connection" && (key == "url" || key == "apiurl" || key == "editorurl")) {
                if (key == "url") {
                    connection.url = value;
                    urlSet = true;
                } else if (key == "apiurl") {
                    connection.apiUrl = value;
                } else {
                    connection.editorUrl = value;
                }
                continue;
            }
            if (value.empty() && key != "togglekey" && section != "openmic") {
                continue;
            }
            if (section == "chat" || section == "menu" || section == "voice" || section == "manualactivation" || section == "openmic") {
                if (section == "openmic" && key == "enabled") {
                    config.openMicEnabled = value == "1";
                    if (value != "0" && value != "1") { argLog.write("config_ignored", "key=openmic.enabled reason=expected_0_or_1"); }
                } else if (section == "openmic" && key == "threshold") {
                    config.openMicThreshold = 0;
                    if (value.size() <= 8 && !value.empty() && std::count(value.begin(), value.end(), '.') <= 1
                        && std::all_of(value.begin(), value.end(), [](unsigned char c) { return (c >= '0' && c <= '9') || c == '.'; })) {
                        try {
                            std::size_t consumed = 0;
                            const auto threshold = std::stod(value, &consumed);
                            if (consumed == value.size() && std::isfinite(threshold) && threshold >= 0.01 && threshold <= 0.25) {
                                config.openMicThreshold = threshold;
                            }
                        } catch (const std::exception&) { /* Malformed bounded tuning leaves AUTO unavailable. */ }
                    }
                    if (config.openMicThreshold == 0) { argLog.write("config_ignored", "key=openmic.threshold reason=invalid_auto_tuning"); }
                } else if (section == "openmic" && key == "enddelayms") {
                    config.openMicEndDelayMs = 0;
                    if (!value.empty() && value.size() <= 4 && std::all_of(value.begin(), value.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) {
                        const auto delay = std::stoul(value);
                        if (delay >= 500 && delay <= 2000) { config.openMicEndDelayMs = static_cast<std::uint32_t>(delay); }
                    }
                    if (config.openMicEndDelayMs == 0) { argLog.write("config_ignored", "key=openmic.enddelayms reason=invalid_auto_tuning"); }
                }
                if (section == "chat" && key == "progressivevoice") {
                    config.progressiveVoice = value == "1";
                    if (value != "0" && value != "1") {
                        argLog.write("config_ignored", "key=chat.progressivevoice reason=expected_0_or_1");
                    }
                }
                if ((key == "togglekey" && section != "openmic") || (key == "mutekey" && section == "openmic")) {
                    auto* selected = &config.voiceBinding;
                    if (section == "chat") {
                        selected = &config.chatBinding;
                    } else if (section == "menu") {
                        selected = &config.menuBinding;
                    } else if (section == "manualactivation") {
                        selected = &config.manualActivationBinding;
                    } else if (section == "openmic") {
                        selected = &config.openMicMuteBinding;
                    }
                    setBinding(*selected, value, SettingSource::INI);
                    if (!selected->configured) {
                        argLog.write("config_ignored", "key=" + section + "." + key + " reason=invalid_key_code action=disabled");
                    }
                }
            }
        }
        config.applyMcmSettings(argMcmPath, argLog);
        // Checked once after both files, so the order of the sections does not matter
        // and one key press can never toggle both the chat panel and the menu.
        config.chatKey = config.chatBinding.effective;
        config.menuKey = config.menuBinding.effective;
        if (config.chatKey != 0 && config.menuKey == config.chatKey) {
            config.menuBinding.effective = 0;
            config.menuBinding.reason = ControlBinding::Reason::COLLISION;
            config.menuKey = MENU_KEY_DISABLED;
            argLog.write("config_ignored", "key=menu.togglekey reason=duplicate_chat_key menu=disabled");
        }
        config.voiceKey = config.voiceBinding.effective;
        // Chat/Menu keep their established priority; a conflicting Voice choice disables Voice only.
        if (config.voiceKey != 0 && (config.voiceKey == config.chatKey || config.voiceKey == config.menuKey)) {
            config.voiceKey = 0;
            config.voiceBinding.effective = 0;
            config.voiceBinding.reason = ControlBinding::Reason::COLLISION;
            argLog.write("config_ignored", "key=voice.togglekey reason=duplicate_chat_menu_key voice=disabled");
        }
        // Existing controls keep precedence over the optional activation navigation key.
        auto& manual = config.manualActivationBinding;
        if (manual.effective != 0 && (manual.effective == config.chatKey || manual.effective == config.menuKey
            || manual.effective == config.voiceKey)) {
            manual.effective = 0;
            manual.reason = ControlBinding::Reason::COLLISION;
            argLog.write("config_ignored", "key=manualactivation.togglekey reason=duplicate_control_key action=disabled");
        }
        // Mute affects AUTO only and never takes a key from an established gameplay control.
        auto& mute = config.openMicMuteBinding;
        if (mute.effective != 0 && (mute.effective == config.chatKey || mute.effective == config.menuKey
            || mute.effective == config.voiceKey || mute.effective == manual.effective)) {
            mute.effective = 0;
            mute.reason = ControlBinding::Reason::COLLISION;
            argLog.write("config_ignored", "key=openmic.mutekey reason=duplicate_control_key action=disabled");
        }
        config.resolveConnection(connection, argLog);
        if (urlSet) {
            argLog.write("config_loaded", "source=ini");
        } else if (iniFound) {
            argLog.write("config_default", "reason=url_not_set");
        }
        return config;
    }

    // MCM Helper creates this file only once a value is changed in the CHIM menu, so a missing file is normal.
    // Only the six known values are read; other sections and keys are skipped without logging their text.
    // The Url, progressive voice and every Open Mic setting cannot be set from this file.
    void PluginConfig::applyMcmSettings(const std::filesystem::path& argPath, Log& argLog) {
        std::ifstream file(argPath);
        if (!file) {
            argLog.write("config_mcm", "status=not_found");
            return;
        }
        std::string   section;
        std::string   key;
        std::string   value;
        std::string   line;
        std::uint32_t applied = 0;
        bool          firstLine = true;
        while (std::getline(file, line)) {
            // The INI writer may start the file with a UTF-8 byte order mark.
            if (firstLine && line.rfind("\xEF\xBB\xBF", 0) == 0) {
                line.erase(0, 3);
            }
            firstLine = false;
            if (!readIniLine(line, section, key, value)) {
                continue;
            }
            ControlBinding* binding = nullptr;
            if (section == "controls" && key == "ichatkey") {
                binding = &chatBinding;
            } else if (section == "controls" && key == "imenukey") {
                binding = &menuBinding;
            } else if (section == "controls" && key == "ivoicekey") {
                binding = &voiceBinding;
            } else if (section == "controls" && key == "imanualactivationkey") {
                binding = &manualActivationBinding;
            }
            if (binding != nullptr) {
                setBinding(*binding, value, SettingSource::MCM);
                if (!binding->configured) {
                    argLog.write("config_ignored", "key=mcm.controls." + key + " reason=invalid_key_code action=disabled");
                }
                ++applied;
            } else if (section == "appearance" && key == "itheme") {
                // The menu stores the list position: 0 is CHIM and 1 is SkyUI-inspired.
                std::string theme;
                if (value == "0") {
                    theme = "chim";
                } else if (value == "1") {
                    theme = "skyui_inspired";
                }
                setTheme(theme, SettingSource::MCM);
                if (appearanceThemeInvalid) {
                    argLog.write("config_ignored", "key=mcm.appearance.itheme reason=invalid_theme appearance=default");
                }
                ++applied;
            } else if (section == "appearance" && key == "isurfaceopacity") {
                setSurfaceOpacity(value, SettingSource::MCM);
                if (appearanceOpacityInvalid) {
                    argLog.write("config_ignored", "key=mcm.appearance.isurfaceopacity reason=invalid_opacity appearance=default");
                }
                ++applied;
            }
        }
        argLog.write("config_mcm", "status=read applied=" + std::to_string(applied));
    }

    // Keeps the existing closed key rules: 1..255 binds, 0/-1 unbinds, anything else disables the action.
    void PluginConfig::setBinding(ControlBinding& argBinding, const std::string& argValue, SettingSource argSource) {
        argBinding.source = argSource;
        argBinding.configured = keyCode(argValue);
        argBinding.effective = argBinding.configured && *argBinding.configured > 0
            ? static_cast<std::uint32_t>(*argBinding.configured) : 0;
        if (!argBinding.configured) {
            argBinding.reason = ControlBinding::Reason::INVALID;
        } else if (argBinding.effective == 0) {
            argBinding.reason = ControlBinding::Reason::UNBOUND;
        } else {
            argBinding.reason = ControlBinding::Reason::BOUND;
        }
    }

    // Only the two closed theme names are accepted; anything else selects the CHIM theme and is marked invalid.
    void PluginConfig::setTheme(const std::string& argName, SettingSource argSource) {
        appearanceThemeSource = argSource;
        appearanceThemeInvalid = argName != "chim" && argName != "skyui_inspired";
        appearanceTheme = appearanceThemeInvalid ? "chim" : argName;
    }

    // Plain two- or three-digit percentages from 85 to 100 without a leading zero; anything else keeps 100 and is marked invalid.
    void PluginConfig::setSurfaceOpacity(const std::string& argValue, SettingSource argSource) {
        appearanceOpacitySource = argSource;
        appearanceOpacityInvalid = true;
        surfaceOpacity = 100;
        if (argValue.size() >= 2 && argValue.size() <= 3
            && std::all_of(argValue.begin(), argValue.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) {
            const auto opacity = std::stoul(argValue);
            if (opacity >= 85 && opacity <= 100 && argValue.front() != '0') {
                surfaceOpacity = static_cast<std::uint32_t>(opacity);
                appearanceOpacityInvalid = false;
            }
        }
    }

    // Comments and blank lines are skipped; section and key names are compared in lower case.
    // A [section] line changes argSection for the lines after it and is not itself a value.
    bool PluginConfig::readIniLine(const std::string& argLine, std::string& argSection, std::string& argKey, std::string& argValue) {
        const auto line = trim(argLine);
        if (line.empty() || line.front() == ';' || line.front() == '#') {
            return false;
        }
        if (line.front() == '[' && line.back() == ']') {
            argSection = lower(trim(line.substr(1, line.size() - 2)));
            return false;
        }
        const auto equals = line.find('=');
        if (equals == std::string::npos) {
            return false;
        }
        argKey = lower(trim(line.substr(0, equals)));
        argValue = trim(line.substr(equals + 1));
        return true;
    }

    // Resolves in order: parse Url (or the default when it is missing), refuse a form this build cannot open or that
    // would need a guess, then check that any older ApiUrl or EditorUrl names the same base. Every refusal clears all
    // three endpoints and logs one fixed reason, so a broken setting never reaches the default or another host.
    void PluginConfig::resolveConnection(const ConnectionInput& argInput, Log& argLog) {
        webSocketUrl.clear();
        apiBase.clear();
        editorUrl.clear();
        auto refuse = [&argLog](const char* argKey, const std::string& argReason, const char* argMigrate) {
            argLog.write("config_ignored", std::string("key=connection.") + argKey + " reason=" + argReason + " connection=disabled"
                + (argMigrate ? std::string(" migrate=") + argMigrate : std::string()));
        };

        ServerUrl::Problem problem = ServerUrl::Problem::NONE;
        const auto         url = ServerUrl::parse(argInput.url.value_or(DEFAULT_URL), &problem);
        if (!url) {
            refuse("url", ServerUrl::problemCode(problem), nullptr);
            return;
        }
        // cpp-httplib is built without a TLS backend; a secure address is refused rather than downgraded.
        if (url->isSecure()) {
            refuse("url", "secure_transport_not_built", nullptr);
            return;
        }
        // An older ws:// Url names a base only through its final /ws route; any other path, such as the direct
        // backend form ws://host:8080/, says nothing about where the API and editor are.
        if (url->isWebSocket() && !url->endsWithWebSocketRoute()) {
            refuse("url", "websocket_path_not_recognized", "set_url_to_http_base");
            return;
        }
        // An http:// base that already ends in the WebSocket route would give ".../ws/ws".
        if (!url->isWebSocket() && url->endsWithWebSocketRoute()) {
            refuse("url", "websocket_route_in_base", "remove_final_ws");
            return;
        }

        const auto  base = url->httpBase();
        std::string reason;
        if (!argInput.apiUrl.empty()) {
            if (!sameBase(argInput.apiUrl, base, false, reason)) {
                refuse("apiurl", reason, "remove_apiurl");
                return;
            }
            argLog.write("config_ignored", "key=connection.apiurl reason=same_as_url migrate=remove_apiurl");
        }
        if (!argInput.editorUrl.empty()) {
            if (!sameBase(argInput.editorUrl, base, true, reason)) {
                refuse("editorurl", reason, "remove_editorurl");
                return;
            }
            argLog.write("config_ignored", "key=connection.editorurl reason=same_as_url migrate=remove_editorurl");
        }

        webSocketUrl = url->webSocketUrl();
        apiBase = base;
        editorUrl = url->route("/editor/");
        argLog.write("connection_config", std::string("source=") + (argInput.url ? "ini" : "default") + " " + url->logFields()
            + (url->isWebSocket() ? " mode=legacy_websocket migrate=set_url_to_http_base" : " mode=base"));
    }

    // Host and scheme case are already normalized by the parser; the path prefix must match exactly, including case.
    // An older EditorUrl was a base the plugin opened at "/characters", so that page and "/editor" are allowed after it.
    // The unstripped base is compared first, so a Url whose own prefix ends in "/editor" still matches itself.
    bool PluginConfig::sameBase(const std::string& argLegacy, const std::string& argBase, bool argEditor, std::string& argProblem) {
        ServerUrl::Problem problem = ServerUrl::Problem::NONE;
        const auto         url = ServerUrl::parse(argLegacy, &problem);
        if (!url) {
            argProblem = ServerUrl::problemCode(problem);
            return false;
        }
        argProblem = "conflicts_with_url";
        if (url->isWebSocket()) {
            return false;
        }
        if (url->httpBase() == argBase) {
            return true;
        }
        if (!argEditor) {
            return false;
        }
        std::string path = url->path();
        for (const std::string page : { "/characters", "/editor" }) {
            if (path.size() >= page.size() && path.compare(path.size() - page.size(), page.size(), page) == 0) {
                path.resize(path.size() - page.size());
                break;
            }
        }
        return url->httpOrigin() + path == argBase;
    }

    // Bounds length before conversion; no signs except the exact legacy unbound alias,
    // trailing junk, embedded whitespace or overflow can produce a binding.
    std::optional<std::int32_t> PluginConfig::keyCode(const std::string& argValue) {
        if (argValue == "-1" || argValue == "0") {
            return argValue == "-1" ? -1 : 0;
        }
        if (argValue.empty() || argValue.size() > 3
            || !std::all_of(argValue.begin(), argValue.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) {
            return std::nullopt;
        }
        const auto code = std::stoul(argValue);
        return code >= 1 && code <= 255 ? std::optional<std::int32_t>(static_cast<std::int32_t>(code)) : std::nullopt;
    }

    // Removes leading and trailing spaces, tabs and line breaks.
    std::string PluginConfig::trim(const std::string& argText) {
        const auto first = argText.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) {
            return {};
        }
        const auto last = argText.find_last_not_of(" \t\r\n");
        return argText.substr(first, last - first + 1);
    }

    // ASCII lower-case copy; bytes outside A-Z are left unchanged.
    std::string PluginConfig::lower(std::string argText) {
        std::transform(argText.begin(), argText.end(), argText.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return argText;
    }
}
