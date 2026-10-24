// The two chat-panel checks the dialogue capture and presentation code needs:
// whether the panel still owns a chat turn, and showing a chat reply in that
// panel. Keeps game capture independent of the chat panel's own state.

#pragma once

#include "requests.h"

#include <cstdint>
#include <string>

namespace chim {
    // Implemented by the chat panel. Both methods are called on the game thread only,
    // from GameDialogueSource's capture and presentation tasks.
    class ChatTurnPresenter {
    public:
        virtual ~ChatTurnPresenter() = default;

        // True while the open panel owns this exact turn for this target.
        virtual bool ownsTurn(const std::string& argTurnId, std::uint32_t argRid) = 0;

        // Shows a chat reply only in the panel session that owns this exact turn and target,
        // after the presentation claim; anything else is refused and never shown on the HUD.
        virtual PresentOutcome present(const TurnFences& argFences, std::uint32_t argRid, const std::string& argSpeaker, const std::string& argText,
            bool argVoiced, bool argContinuation = false, const std::vector<DisplaySegment>& argSegments = {}) = 0;
    };
}
