// The bounded recent conversation kept after the chat panel closed (see RecentConversation.h).

#include "features/chat/RecentConversation.h"

#include <utility>

namespace chim {
    // An empty instance ID never matches, so a session that was never fenced is not kept.
    bool RecentConversation::sameGame(const RecentFence& argA, const RecentFence& argB) {
        return !argA.instanceId.empty() && argA.instanceId == argB.instanceId && argA.loadGeneration == argB.loadGeneration;
    }

    // Walks from the newest line back and keeps lines while both bounds hold, so the end
    // of the conversation is always kept and older lines are dropped first. Lines the panel
    // dropped earlier also count as truncation.
    void RecentConversation::retain(const RecentFence& argSession, const RecentFence& argCurrent, std::deque<ChatLine> argLines,
        bool argEarlierDropped) {
        clear();
        if (!sameGame(argSession, argCurrent)) {
            return;
        }
        std::size_t bytes = 0;
        std::size_t keep = 0;
        for (auto line = argLines.rbegin(); line != argLines.rend() && keep < MAX_LINES; ++line) {
            auto size = line->speaker.size() + line->text.size();
            for (const auto& segment : line->segments) {
                size += segment.kind.size() + segment.text.size();
            }
            if (size > MAX_TEXT_BYTES - bytes) {
                break;
            }
            bytes += size;
            ++keep;
        }
        memberTruncated = argEarlierDropped || keep < argLines.size();
        while (argLines.size() > keep) {
            argLines.pop_front();
        }
        memberLines = std::move(argLines);
        memberFence = argSession;
    }

    // Also forgets the fence, so nothing can match it again.
    void RecentConversation::clear() {
        memberLines.clear();
        memberTruncated = false;
        memberFence = RecentFence();
    }

    // Lines of another game are dropped here, not only hidden.
    RecentSnapshot RecentConversation::snapshot(const RecentFence& argCurrent) {
        RecentSnapshot result;
        if (!sameGame(memberFence, argCurrent)) {
            clear();
            return result;
        }
        result.lines = memberLines;
        result.truncated = memberTruncated;
        return result;
    }
}
