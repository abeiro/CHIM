// Small text helpers shared by the features that send game text to the server.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace chim {
    // Text helpers with no game or network dependency.
    class Text {
    public:
        // Cuts argText to at most argLimit bytes without splitting a UTF-8 character.
        static std::string limit(std::string argText, std::size_t argLimit) {
            if (argText.size() <= argLimit) {
                return argText;
            }
            auto end = argLimit;
            while (end > 0 && (static_cast<unsigned char>(argText[end]) & 0xC0) == 0x80) {
                --end;
            }
            argText.resize(end);
            return argText;
        }

        // Copies a C string the game may leave null; null becomes an empty string.
        static std::string from(const char* argText) {
            return argText ? std::string(argText) : std::string();
        }

        // The text trimmed of outer spaces and tabs, with ASCII letters lowered, for comparing display names
        // ("  Iron Ore " and "iron ore" fold the same). Other bytes are kept as they are.
        static std::string folded(std::string_view argText) {
            const auto first = argText.find_first_not_of(" \t");
            if (first == std::string_view::npos) {
                return {};
            }
            const auto last = argText.find_last_not_of(" \t");
            std::string result(argText.substr(first, last - first + 1));
            for (auto& character : result) {
                if (character >= 'A' && character <= 'Z') {
                    character = static_cast<char>(character - 'A' + 'a');
                }
            }
            return result;
        }

        // Encodes bytes as standard base64 (with "=" padding), for binary data sent inside JSON.
        static std::string base64(std::string_view argBytes) {
            static constexpr char ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string encoded;
            encoded.reserve((argBytes.size() + 2) / 3 * 4);
            for (std::size_t index = 0; index < argBytes.size(); index += 3) {
                const auto remaining = argBytes.size() - index;
                const std::uint32_t chunk = static_cast<std::uint32_t>(static_cast<unsigned char>(argBytes[index])) << 16 |
                                            (remaining > 1 ? static_cast<std::uint32_t>(static_cast<unsigned char>(argBytes[index + 1])) << 8 : 0u) |
                                            (remaining > 2 ? static_cast<std::uint32_t>(static_cast<unsigned char>(argBytes[index + 2])) : 0u);
                encoded += ALPHABET[(chunk >> 18) & 0x3F];
                encoded += ALPHABET[(chunk >> 12) & 0x3F];
                encoded += remaining > 1 ? ALPHABET[(chunk >> 6) & 0x3F] : '=';
                encoded += remaining > 2 ? ALPHABET[chunk & 0x3F] : '=';
            }
            return encoded;
        }
    };
}
