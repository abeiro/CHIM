// The recent conversation: a bounded in-memory copy of the lines the latest chat panel
// session showed, kept after that panel closed so the master menu can show it. It is
// not saved, is not a history and does not record whether a line was heard. It has no
// CommonLibSSE or game dependency, so it is part of chim_transport and can be checked
// outside Skyrim.

#pragma once

#include "chat.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>

namespace chim {
    // The game a chat session belonged to: the process's game instance ID and the load
    // generation. A load, a new game or another process never has the same fence.
    struct RecentFence {
        std::string   instanceId;
        std::uint32_t loadGeneration = 0;
    };

    // A copy of the retained lines; truncated is true when older lines did not fit.
    struct RecentSnapshot {
        std::deque<ChatLine> lines;
        bool                 truncated = false;
    };

    // Holds at most one session's lines. Not thread-safe: the chat panel and the menu
    // use it on the game thread only.
    class RecentConversation {
    public:
        // At most this many lines and this many speaker and text bytes in total are kept.
        static constexpr std::size_t MAX_LINES = MAX_CHAT_LINES;
        static constexpr std::size_t MAX_TEXT_BYTES = 32768;

        // Replaces the retained lines with the newest of argLines that fit, when the session
        // still belongs to the current game (argSession equals argCurrent). A session of an
        // earlier load or process only clears what was retained. argEarlierDropped is true
        // when the panel already dropped older lines of the session; the snapshot is then
        // marked truncated even if every line in argLines fits.
        void retain(const RecentFence& argSession, const RecentFence& argCurrent, std::deque<ChatLine> argLines, bool argEarlierDropped);

        // Drops the retained lines.
        void clear();

        // A copy of the retained lines when they belong to argCurrent; lines of another
        // game are dropped and an empty snapshot is returned.
        RecentSnapshot snapshot(const RecentFence& argCurrent);

        // Number of lines retained, whatever their fence; for logging.
        [[nodiscard]] std::size_t size() const { return memberLines.size(); }

    private:
        // True when both fences name the same game instance and load generation.
        static bool sameGame(const RecentFence& argA, const RecentFence& argB);

        RecentFence          memberFence;
        std::deque<ChatLine> memberLines;
        bool                 memberTruncated = false;
    };
}
