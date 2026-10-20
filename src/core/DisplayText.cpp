// Display-safe text copies and ASCII lower-casing for the plugin (see DisplayText.h).

#include "core/DisplayText.h"

#include <algorithm>
#include <cctype>

namespace chim {
    // Filters byte by byte, then cuts at most argMaxBytes - 3 bytes plus "...",
    // stepping back over UTF-8 continuation bytes so no character is split.
    std::string DisplayText::copy(std::string_view argText, std::size_t argMaxBytes, bool argKeepBrackets) {
        std::string out;
        out.reserve((std::min)(argText.size(), argMaxBytes));
        for (const char ch : argText) {
            const auto byte = static_cast<unsigned char>(ch);
            if (!argKeepBrackets && (byte == '<' || byte == '>')) {
                continue;
            }
            out += (byte < 0x20 || byte == 0x7F) ? ' ' : ch;
        }
        if (out.size() <= argMaxBytes) {
            return out;
        }
        std::size_t cut = argMaxBytes - 3;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) {
            --cut;
        }
        out.resize(cut);
        return out + "...";
    }

    // Lower-cases ASCII letters only; other bytes are kept as they are.
    std::string DisplayText::asciiLower(std::string argText) {
        std::ranges::transform(argText, argText.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return argText;
    }
}
