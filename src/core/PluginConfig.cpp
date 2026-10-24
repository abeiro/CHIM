// Reads chim.ini into PluginConfig. The parser accepts only the keys the plugin
// uses and logs whether the settings came from the file or from the defaults.

#include "core/PluginConfig.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace chim {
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
                && section != "manualactivation") || equals == std::string::npos) {
                continue;
            }
            const auto key = lower(trim(line.substr(0, equals)));
            const auto value = trim(line.substr(equals + 1));
            if (section == "connection" && key == "editorurl") {
                config.editorUrl = value;
                continue;
            }
            if (value.empty() && key != "togglekey") {
                continue;
            }
            if (section == "chat" || section == "menu" || section == "voice" || section == "manualactivation") {
                if (section == "chat" && key == "progressivevoice") {
                    config.progressiveVoice = value == "1";
                    if (value != "0" && value != "1") {
                        argLog.write("config_ignored", "key=chat.progressivevoice reason=expected_0_or_1");
                    }
                }
                if (key == "togglekey") {
                    auto* selected = &config.voiceBinding;
                    if (section == "chat") {
                        selected = &config.chatBinding;
                    } else if (section == "menu") {
                        selected = &config.menuBinding;
                    } else if (section == "manualactivation") {
                        selected = &config.manualActivationBinding;
                    }
                    auto& binding = *selected;
                    binding.fromIni = true;
                    binding.configured = keyCode(value);
                    binding.effective = binding.configured && *binding.configured > 0
                        ? static_cast<std::uint32_t>(*binding.configured) : 0;
                    binding.reason = !binding.configured ? ControlBinding::Reason::INVALID
                        : binding.effective == 0 ? ControlBinding::Reason::UNBOUND : ControlBinding::Reason::BOUND;
                    if (!binding.configured) {
                        argLog.write("config_ignored", "key=" + section + ".togglekey reason=invalid_key_code action=disabled");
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
