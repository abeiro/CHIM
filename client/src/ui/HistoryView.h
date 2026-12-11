// Read-only public conversation history. Native code owns the load, opening and refresh receipts;
// the server decides which fields are eligible before returning text. PrismaUI stays inside this view.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include "core/LoadEpoch.h"

namespace chim {
    class HistoryView {
    public:
        // history.js sets window.chim4HistoryVersion; a page that answers another version is never shown.
        static constexpr auto PAGE_VERSION = "2";
        // Created after the other views; there is no new shortcut or saved setting.
        static void init();
        // The master menu must release its actual focus before this view can take it.
        static void openFromMenu();
        // Save invalidation retires every response and removes all displayed text.
        static void onGameEnding();
        // Used by existing gameplay admission guards on the game thread.
        static bool isVisible() { return isOpen; }
        // Game thread, from the chat's Recent Context: a line was added. While the window is open the
        // history is read again without clearing the rows first. One read runs at a time; lines that
        // arrive meanwhile ask for one more read when it answers, so a burst costs at most two.
        static void onLineAdded();

    private:
        // DOM callbacks can arrive on another thread; generations invalidate the old page immediately.
        static void onDomReady(std::uint64_t argGeneration);
        // Only current opening/page/load commands can refresh or close this view.
        static void onCommand(std::string argJson, std::uint64_t argGeneration, std::uint64_t argEpoch);
        // Uses the existing ordered HTTP queue; results return to the game thread before touching the view.
        // argQuiet keeps the rows shown until the answer replaces them (a live update, not a Refresh).
        static void refresh(std::uint64_t argRequest = 0, bool argQuiet = false);
        // Releases input and retires the current opening without reopening a parent.
        static void close();
        // Sends only a constructed public DTO, never an HTTP body or error text.
        static void sendState(const std::string& argStatus, const std::string& argItems = "[]");
        static inline void* prisma = nullptr;
        static inline std::uint64_t view = 0;
        static inline std::atomic<std::uint64_t> latestGeneration{0};
        static inline std::uint64_t generation = 0;
        static inline std::uint64_t opening = 0;
        static inline std::uint64_t request = 0;
        static inline bool compatible = false;
        static inline bool isOpen = false;
        static inline LoadSession session;
        // A read of this opening is waiting for its answer, and a line arrived while it did.
        static inline bool reading = false;
        static inline bool readAgain = false;
    };
}
