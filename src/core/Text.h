// Small text helpers shared by the features that send game text to the server.

#pragma once

#include <cstddef>
#include <string>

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
    };
}
