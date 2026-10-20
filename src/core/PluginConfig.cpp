// Reads chim.ini into PluginConfig. The parser accepts only the keys the plugin
// uses and logs whether the settings came from the file or from the defaults.

#include "core/PluginConfig.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace chim {
    // Reads the file line by line, tracking the current section. Comments, unknown
    // sections, unknown keys and empty values are skipped; an invalid ToggleKey is
    // logged and ignored so one bad value does not discard the other settings.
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
            if ((section != "connection" && section != "chat") || equals == std::string::npos) {
                continue;
            }
            const auto key = lower(trim(line.substr(0, equals)));
            const auto value = trim(line.substr(equals + 1));
            if (value.empty()) {
                continue;
            }
            if (section == "chat") {
                if (key == "togglekey") {
                    const bool digits = value.size() <= 3 && std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
                    const auto code = digits ? std::stoul(value) : 0UL;
                    if (code >= 1 && code <= 255) {
                        config.chatKey = static_cast<std::uint32_t>(code);
                    } else {
                        argLog.write("config_ignored", "key=chat.togglekey reason=invalid_key_code");
                    }
                }
            } else if (key == "url") {
                config.url = value;
                urlSet = true;
            } else if (key == "apiurl") {
                config.apiUrl = value;
            }
        }
        if (urlSet) {
            argLog.write("config_loaded", "source=ini");
        } else {
            argLog.write("config_default", "reason=url_not_set");
        }
        return config;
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
