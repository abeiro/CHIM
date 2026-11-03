// The three chat-panel checks the game voice needs: whether the panel still owns a
// spoken chat turn, and telling the panel when that turn's playback started or
// settled. Keeps the game voice independent of the chat panel's own state.

#pragma once

#include <cstdint>
#include <string>

namespace chim {
    // How an owned voice settled. STOP_UNCERTAIN means Play() was attempted, the handle was
    // valid just before Stop and the stop could not be confirmed; it is never spoken.
    enum class VoiceEnding {
        SPOKEN,
        NOT_SPOKEN,
        STOP_UNCERTAIN
    };

    // Implemented by the chat panel. Every method is called on the game thread only,
    // from GameVoice's start, state-check and ending tasks.
    class VoiceTurnOwner {
    public:
        virtual ~VoiceTurnOwner() = default;

        // True while the open panel owns this exact turn and target and that turn is
        // the one being spoken, so a voice may keep playing.
        virtual bool ownsVoice(const std::string& argTurnId, std::uint32_t argRid) = 0;

        // Playback of the owned voiced reply was observed.
        virtual void voiceStarted(const std::string& argTurnId) = 0;

        // The voice of argTurnId settled. Applies only to the panel session that
        // still owns it; a closed or reopened panel is never touched. argReason is
        // empty for SPOKEN and may be empty for STOP_UNCERTAIN.
        virtual void voiceEnded(const std::string& argTurnId, VoiceEnding argEnding, const std::string& argReason) = 0;
    };
}
