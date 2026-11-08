// Shows the plugin's AI lines as game subtitles. The subtitles carry a mark so the ambient
// dialogue capture (ContextEvents) does not report the plugin's own lines back to the server.

#pragma once

#include <cstdint>
#include <string>

namespace chim {
    // Game-thread helper around RE::SubtitleManager.
    class Subtitles {
    public:
        // Value written to SubtitleInfo::pad04 on the plugin's own subtitles.
        static constexpr std::uint32_t AI_SUBTITLE_MARK = 0xABCD;

        // Replaces the subtitles on screen with argText said by argSpeaker, shown even when the speaker
        // is far away. Returns whether the entry was dispatched. Game thread only.
        static bool show(RE::TESObjectREFR* argSpeaker, const std::string& argText);

        // Removes the plugin's own subtitles said by argSpeaker, leaving the game's subtitles alone.
        // Game thread only.
        static void clear(RE::TESObjectREFR* argSpeaker);
    };
}
