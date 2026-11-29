// Hosts the configured server's existing pages without giving the remote document a native command bridge.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include "core/LoadEpoch.h"

namespace chim {
    class BrowserView {
    public:
        // The only server pages this view opens. Each maps to one fixed chevo path in serverUrl; there is
        // no way to ask for any other path.
        enum class Page { HOME, REQUEST_LOGS, BACKGROUND_LIFE, DIARIES, QUEST_MANAGER };
        // Page version checked against window.chim4BrowserVersion before the view is used.
        static constexpr auto PAGE_VERSION = "2";
        // Creates only the local shell; no server page is loaded until an explicit open.
        static void init();
        // The CHIM menu releases focus before this view loads one of the fixed pages.
        static void openFromMenu(Page argPage);
        // For a window that has already closed itself and given up focus, such as CHIM Actions.
        static void openAfterHandoff(Page argPage);
        // A game transition discards the page, including drafts; submitted saves are not rolled back.
        static void onGameEnding();
        // Admission checks run on the game thread.
        static bool isVisible() { return isOpen; }

    private:
        // A replacement local document must complete its own version handshake.
        static void onDomReady(std::uint64_t argGeneration);
        // Only the current local document may close its current opening.
        static void onCommand(std::string argJson, std::uint64_t argGeneration);
        // Shared admission checks and opening, after the caller has released its own focus.
        static void open(Page argPage);
        // Constructs one of the fixed paths from a strictly checked configured HTTP base.
        static std::string serverUrl(Page argPage);
        // No script source is constructed from a URL or server content.
        static void sendState(const char* argStatus, const std::string& argUrl = "");
        // Clears remote content, releases focus and retires the opening.
        static void close();
        static inline void* prisma = nullptr;
        static inline std::uint64_t view = 0;
        static inline std::atomic<std::uint64_t> latestGeneration{0};
        static inline std::uint64_t generation = 0;
        static inline std::uint64_t opening = 0;
        static inline bool compatible = false;
        static inline bool isOpen = false;
    };
}
