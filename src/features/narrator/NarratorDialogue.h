#pragma once

#include "features/narrator/NarratorCheckpoint.h"

#include <functional>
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
        using VoiceCommit = std::function<bool(const std::function<bool()>&)>;

        // Resolves the exact co-save token after the ordinary save synchronization is queued.
        static void onLoad(const LoadSession& argSession);
        // Any thread: a narrator reply is still being generated.
        static bool hasPendingReply();

        static void onMessageAvailable(const nlohmann::json& argFrame);
        static void cancel(const LoadSession& argSession);

        // The chat target is opt-in; choosing an NPC leaves the saved narrator selection intact.
        static void setTarget(const LoadSession& argSession, bool argNarrator);
        static bool isTarget(const LoadSession& argSession);
        static std::string status(const LoadSession& argSession);
        static std::optional<Turn> begin(const LoadSession& argSession, std::string_view argExpectedTarget = {});
        static std::optional<Turn> beginVoice(const LoadSession& argSession, std::uint64_t argAdmission);
        static bool voiceCurrent(const Turn& argTurn);
        static void voiceStatus(const Turn& argTurn, std::uint64_t argTake, std::string_view argText);
        static void retireVoiceStatus(std::uint64_t argTake);
        static bool sendLine(Turn argTurn, std::string argText);
        static bool sendVoice(Turn argTurn, std::string argText, VoiceCommit argCommit);
        static bool requestCommentary(Turn argTurn);
        static bool edit(const LoadSession& argSession, std::string argNarrator, nlohmann::json argSettings, std::string_view argExpectedParent);
        static bool select(const LoadSession& argSession, std::string argNarrator, std::string_view argExpectedParent);

    private:
        static std::optional<Turn> beginTurn(const LoadSession& argSession, std::string_view argExpectedTarget, std::uint64_t argAdmission, bool argVoice);
        static bool sendInput(Turn argTurn, std::string argText, VoiceCommit argCommit);
    };
}
