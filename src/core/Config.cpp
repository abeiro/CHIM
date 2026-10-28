// Reads chim.ini. A small line reader is used instead of the Windows profile API, so relative
// paths resolve against the game folder and no Windows header is needed here.

#include "core/Config.h"

#include <spdlog/fmt/ranges.h>

#include <algorithm>
#include <cctype>
#include <fstream>

namespace chim {
    Config& Config::get() {
        // Function-local static: created on first use, before any worker thread exists.
        static Config instance;
        return instance;
    }

    void Config::load(const std::filesystem::path& argPath) {
        // Reads "key=value" lines; ";" and "#" start comments and "[name]" opens a section.
        std::ifstream file(argPath);
        if (!file) {
            spdlog::warn("config_default reason=file_not_found path={}", argPath.string());
            return;
        }

        auto&       config = get();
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
            const auto separator = line.find('=');
            if (separator == std::string::npos) {
                continue;
            }
            const auto key = lower(trim(line.substr(0, separator)));
            const auto value = trim(line.substr(separator + 1));
            if (section == "connection" && key == "apiurl") {
                config.apiUrl = value;
            } else if (section == "connection" && key == "socketurl") {
                config.socketUrl = value;
            } else if (section == "npcs" && key == "actorkeywords") {
                config.npcKeywords = list(value);
            } else if (section == "npcs" && key == "races") {
                config.npcRaces = list(value);
            } else if (section == "context" && key == "listendistance") {
                // A value that is not a positive number keeps the default.
                try {
                    const auto distance = std::stof(value);
                    if (distance > 0) {
                        config.listenDistance = distance;
                    }
                } catch (const std::exception&) {
                    spdlog::warn("config_ignored key=ListenDistance value={}", value);
                }
            }
        }
        spdlog::info("config_loaded path={} api_url={} socket_url={} npc_keywords={} npc_races={} listen_distance={}", argPath.string(), config.apiUrl, config.socketUrl,
            fmt::join(config.npcKeywords, ","), fmt::join(config.npcRaces, ","), config.listenDistance);
    }

    std::string Config::trim(const std::string& argText) {
        // Only ASCII whitespace is trimmed; the file is expected to be plain ASCII or UTF-8.
        const auto first = argText.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) {
            return {};
        }
        const auto last = argText.find_last_not_of(" \t\r\n");
        return argText.substr(first, last - first + 1);
    }

    std::vector<std::string> Config::list(const std::string& argText) {
        // Splits on commas, trims each item and drops empty ones, so "a, b,," gives {"a", "b"}.
        std::vector<std::string> items;
        std::size_t              start = 0;
        while (start <= argText.size()) {
            const auto end = (std::min)(argText.find(',', start), argText.size());
            if (auto item = trim(argText.substr(start, end - start)); !item.empty()) {
                items.push_back(std::move(item));
            }
            start = end + 1;
        }
        return items;
    }

    std::string Config::lower(std::string argText) {
        // unsigned char cast avoids undefined behaviour for bytes above 127.
        std::transform(argText.begin(), argText.end(), argText.begin(), [](unsigned char argChar) { return static_cast<char>(std::tolower(argChar)); });
        return argText;
    }
}
