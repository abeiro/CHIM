// The plugin's location and dialogue sources for the request handler: player-location
// reads, dialogue-target captures and reply presentation, each run as one bounded
// game-thread task. Both sources are created at plugin load and never destroyed.

#pragma once

#include "context.h"
#include "requests.h"
#include "skyrim/ChatTurnPresenter.h"
#include "skyrim/GameState.h"
#include "skyrim/GameTaskDispatcher.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace chim {
    // LocationSource for the plugin: answers player-location queries from the game thread.
    class GameLocationSource final : public LocationSource {
    public:
        // Keeps references to the process-lifetime load state and task dispatcher.
        GameLocationSource(GameState& argState, GameTaskDispatcher& argTasks);

        GameLocationSource(const GameLocationSource&) = delete;
        GameLocationSource& operator=(const GameLocationSource&) = delete;

        // Atomics only; GameState::loadContext() reads the generation before the loaded flag.
        LoadContext loadContext() override { return memberState.loadContext(); }

        // Request worker: checks the load state copied at receipt, then reads the location in
        // one bounded game-thread task. Task failures become allowlisted error codes; nothing is
        // reported as captured unless the task finished.
        CaptureOutcome capture(const LoadContext& argContext, std::chrono::milliseconds argWait) override;

    private:
        // Game thread only and read-only: nothing in the game is changed. Load
        // state and menus are checked before any game object is dereferenced.
        CaptureOutcome readPlayerLocation(std::uint32_t argGeneration) const;

        GameState&          memberState;
        GameTaskDispatcher& memberTasks;
    };

    // DialogueSource for the plugin: dialogue captures and reply presentation run as bounded game-thread tasks.
    class GameDialogueSource final : public DialogueSource {
    public:
        // Reuses the bounded game-thread task boundary without capturing or impersonating an actor.
        PresentOutcome presentNarratorTurn(const TurnFences& argFences, const NarratorTarget& argTarget,
            const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argDeadline,
            std::chrono::milliseconds argWait) override;
        // Keeps references to the process-lifetime load state, context, task dispatcher and chat panel.
        GameDialogueSource(GameState& argState, GameContext& argContext, GameTaskDispatcher& argTasks, ChatTurnPresenter& argChat);

        GameDialogueSource(const GameDialogueSource&) = delete;
        GameDialogueSource& operator=(const GameDialogueSource&) = delete;

        // Request worker: refuses a changed context at once, then captures the target in one
        // bounded game-thread task; task failures become allowlisted error codes.
        SnapshotOutcome captureTurn(const TurnFences& argFences, std::uint32_t argRid, std::chrono::milliseconds argWait) override;

        // Request worker: presents a text-only reply.
        PresentOutcome presentTurn(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
            const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
            std::chrono::milliseconds argWait) override;

        // Request worker: presents a reply that will also be spoken, so the turn stays the voice turn.
        PresentOutcome presentVoicedTurn(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
            const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
            std::chrono::milliseconds argWait) override;

        // Request worker: one tagged display, using the same text or voice ownership claim.
        PresentOutcome presentNarrationTurn(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
            const std::string& argSpeaker, const std::string& argText, const std::vector<DisplaySegment>& argSegments, bool argVoiced,
            std::chrono::steady_clock::time_point argLocalDeadline, std::chrono::milliseconds argWait) override;

        // Request worker: presents a subsequent line under the existing voice ownership.
        PresentOutcome presentSegment(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
            const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
            std::chrono::milliseconds argWait) override;

        // Request worker: one cumulative tagged transcript under the original retained voice claim.
        PresentOutcome presentProgressiveNarration(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
            const std::string& argSpeaker, const std::string& argText, const std::vector<DisplaySegment>& argSegments, bool argContinuation,
            std::chrono::steady_clock::time_point argLocalDeadline, std::chrono::milliseconds argWait) override;

    private:
        // Game thread: whether the turn is still the active turn of the unchanged
        // ready context. Returns an allowlisted reason, or nullptr when it is.
        const char* turnFenceFailure(const TurnFences& argFences) const;

        // Presentation variant: a turn that is no longer active is reported as
        // CANCELLED when no newer turn exists, TURN_SUPERSEDED otherwise.
        const char* presentFenceFailure(const TurnFences& argFences) const;

        // Game thread only and read-only. Resolves the explicit target rid (no
        // nearest-actor substitution) and copies it, the player and the location.
        SnapshotOutcome captureDialogue(const TurnFences& argFences, std::uint32_t argRid);

        // Game thread. Final guard, then presentation: the fences, the deadline and
        // the target's availability, distance and provenance are re-checked before the
        // presentation claim (see the definition for the claim's cut-off).
        PresentOutcome presentDialogue(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
            const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argDeadline, bool argVoiced, bool argContinuation, const std::vector<DisplaySegment>& argSegments);

        // Game thread, run as presentNarratorTurn()'s task: re-checks the instance, load state,
        // menus, context, deadline and panel ownership, then begins the turn and shows it in its panel.
        PresentOutcome presentNarratorText(const TurnFences& argFences, const NarratorTarget& argTarget, const std::string& argSpeaker,
            const std::string& argText, std::chrono::steady_clock::time_point argDeadline);

        // Runs presentDialogue() in one bounded game-thread task and maps the task status to an
        // outcome. A task that started but did not finish is reported as unknown, never as
        // presented or not presented.
        PresentOutcome present(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
            const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
            std::chrono::milliseconds argWait, bool argVoiced, bool argContinuation = false, const std::vector<DisplaySegment>& argSegments = {});

        GameState&          memberState;
        GameContext&        memberContext;
        GameTaskDispatcher& memberTasks;
        ChatTurnPresenter&  memberChat;
    };
}
