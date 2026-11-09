#pragma once

#include "features/narrator/NarratorCheckpoint.h"

#include <nlohmann/json.hpp>

namespace chim {
    class NarratorDialogue {
    public:
        static constexpr auto TRANSCRIBE_PATH = "/api/v1/narrator/transcribe";
        // Local playback permission travels with the input, including through push-to-talk transcription.
        struct Turn {
            NarratorCheckpoint::Operation checkpoint;
            std::uint64_t admission;
        };

        // Resolves the exact co-save token after the ordinary save synchronization is queued.
        static void onLoad(const LoadSession& argSession);
        static void onMessageAvailable(const nlohmann::json& argFrame);
        static void cancel(const LoadSession& argSession);

        // The chat target is opt-in; choosing an NPC leaves the saved narrator selection intact.
        static void setTarget(const LoadSession& argSession, bool argNarrator);
        static bool isTarget(const LoadSession& argSession);
        static std::string status(const LoadSession& argSession);
        static std::optional<Turn> begin(const LoadSession& argSession, std::string_view argExpectedTarget = {});
        static bool sendLine(Turn argTurn, std::string argText);
        static bool requestCommentary(Turn argTurn);
        static bool edit(const LoadSession& argSession, std::string argNarrator, nlohmann::json argSettings, std::string_view argExpectedParent);
        static bool select(const LoadSession& argSession, std::string argNarrator, std::string_view argExpectedParent);
    };
}
