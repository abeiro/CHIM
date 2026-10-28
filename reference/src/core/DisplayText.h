// Stateless text helpers for what the plugin shows in the console, on the HUD
// and in the chat panel, and for case-insensitive plugin-name comparison. No
// SKSE or game dependency; callable from any thread.

#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace chim {
    // Display-safe copies of untrusted text. Holds no state.
    class DisplayText {
    public:
        // Display copy: control bytes become spaces, markup brackets are removed
        // unless argKeepBrackets (the chat panel renders plain text), and text
        // longer than argMaxBytes is cut on a UTF-8 boundary with "...".
        static std::string copy(std::string_view argText, std::size_t argMaxBytes, bool argKeepBrackets = false);

        // ASCII lower-case copy, used for case-insensitive plugin names.
        static std::string asciiLower(std::string argText);
    };
}
