// Reads chim.ini into PluginConfig. The parser accepts only the keys the plugin
// uses and logs whether the settings came from the file or from the defaults.

#include "core/PluginConfig.h"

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
            + ",\"themeSource\":\"" + (appearanceThemeInvalid ? "invalid_default" : appearanceThemeConfigured ? "ini" : "default")
            + "\",\"opacitySource\":\"" + (appearanceOpacityInvalid ? "invalid_default" : appearanceOpacityConfigured ? "ini" : "default") + "\"}";
    }

    // Reads the file line by line, tracking the current section. Comments, unknown
    // sections and unknown keys are skipped; an explicit invalid ToggleKey disables only
    // that action. No input value is written back or copied into diagnostics. A menu
    // key that equals the chat key disables the menu.
    PluginConfig PluginConfig::load(const std::filesystem::path& argPath, Log& argLog) {
        PluginConfig  config;
        std::ifstream file(argPath);
        if (!file) {
            argLog.write("config_default", "reason=ini_not_found");
            return config;
        }

        bool        urlSet = false;
        std::string section;
        std::string line;
        while (std::getline(file, line)) {
            line = trim(line);
            if (line.empty() || line.front() == ';' || line.front() == '#') {
                continue;
            }
            if (line.front() == '[' && line.back() == ']') {
                section = lower(trim(line.substr(1, line.size() - 2)));
                continue;
            }
            const auto equals = line.find('=');
            if ((section != "connection" && section != "chat" && section != "menu" && section != "voice"
                && section != "manualactivation" && section != "openmic" && section != "appearance") || equals == std::string::npos) {
                continue;
            }
            const auto key = lower(trim(line.substr(0, equals)));
            const auto value = trim(line.substr(equals + 1));
            if (section == "appearance") {
                if (key == "theme") {
                    config.appearanceThemeConfigured = true;
                    config.appearanceThemeInvalid = value != "chim" && value != "skyui_inspired";
                    config.appearanceTheme = config.appearanceThemeInvalid ? "chim" : value;
                } else if (key == "surfaceopacity") {
                    config.appearanceOpacityConfigured = true;
                    config.appearanceOpacityInvalid = true;
                    config.surfaceOpacity = 100;
                    if (value.size() >= 2 && value.size() <= 3
                        && std::all_of(value.begin(), value.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) {
                        const auto opacity = std::stoul(value);
                        if (opacity >= 85 && opacity <= 100 && value.front() != '0') {
                            config.surfaceOpacity = static_cast<std::uint32_t>(opacity);
                            config.appearanceOpacityInvalid = false;
                        }
                    }
                }
                continue;
            }
            if (section == "connection" && key == "editorurl") {
                config.editorUrl = value;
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
                    auto& binding = *selected;
                    binding.fromIni = true;
                    binding.configured = keyCode(value);
                    binding.effective = binding.configured && *binding.configured > 0
                        ? static_cast<std::uint32_t>(*binding.configured) : 0;
                    binding.reason = !binding.configured ? ControlBinding::Reason::INVALID
                        : binding.effective == 0 ? ControlBinding::Reason::UNBOUND : ControlBinding::Reason::BOUND;
                    if (!binding.configured) {
                        argLog.write("config_ignored", "key=" + section + "." + key + " reason=invalid_key_code action=disabled");
                    }
                }
            } else if (key == "url") {
                config.url = value;
                urlSet = true;
            } else if (key == "apiurl") {
                config.apiUrl = value;
            }
        }
        // Checked once after the whole file, so the order of the sections does not matter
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
        if (urlSet) {
            argLog.write("config_loaded", "source=ini");
        } else {
            argLog.write("config_default", "reason=url_not_set");
        }
        return config;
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
