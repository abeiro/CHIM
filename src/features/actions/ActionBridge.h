// The one bounded path from the request worker to the game thread for native actions. The
// bridge implements ActionSource on top of the shared GameTaskDispatcher: it refuses an action
// type nobody implements before any game work, and runs every capture and execution as one
// game-thread task that re-checks the stop flag, the start deadline, the exact client,
// revision and load, and both actors' loaded state and registered provenance before anything
// acts. The game itself is reached only through ActionWorld, so the same checks run in
// chim.dll (ActionExecutor) and in offline checks and the chim_probe simulation. It has no
// CommonLibSSE dependency.

#pragma once

#include "context.h"
#include "features/actions/ActionSource.h"
#include "skyrim/GameTaskDispatcher.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace chim {
    // The game as the bridge sees it. capabilities() may be called on any thread; every other
    // method is called on the game thread only, from inside the bridge's one task, and must not
    // wait. The object must outlive every game-thread task the bridge queued.
    class ActionWorld {
    public:
        virtual ~ActionWorld() = default;

        // The catalogue capabilities that have a real handler, for example "action.follow.v1".
        // Fixed for the object's lifetime; empty means nothing is registered or run.
        virtual std::vector<std::string> capabilities() const = 0;

        // True while a game is loaded in exactly argLoadGeneration and no Main Menu or loading
        // screen is open.
        virtual bool loadCurrent(std::uint32_t argLoadGeneration) = 0;

        // The NPCs whose exact provenance the server already knows as characters. Never a
        // guess: an NPC the server does not know makes it refuse the whole registration.
        virtual std::vector<ActionBinding> knownBindings() = 0;

        // Resolves argRid to a loaded, enabled, living actor and copies its rid and placed
        // provenance into argOut. Returns nullptr on success, or a short reason why not.
        virtual const char* loadedActor(std::uint32_t argRid, ActionBinding& argOut) = 0;

        // Runs the action once, after every check has passed. COMPLETED or FAILED only when
        // that outcome is certain.
        virtual ActionExecution perform(const ActionCommand& argCommand) = 0;
    };

    // ActionSource for both the plugin and the probe. Called on the request worker only. Holds
    // no state of its own beyond references to the dispatcher, context and world, which must
    // outlive both the request worker and any task it queued on the game thread.
    class ActionBridge final : public ActionSource {
    public:
        // Keeps references to the shared game-task dispatcher, the local context and the world.
        ActionBridge(GameTaskDispatcher& argTasks, GameContext& argContext, ActionWorld& argWorld);

        ActionBridge(const ActionBridge&) = delete;
        ActionBridge& operator=(const ActionBridge&) = delete;

        // The world's capabilities, unchanged.
        std::vector<std::string> capabilities() override;

        // Without capabilities, returns no bindings and schedules nothing. Otherwise one bounded
        // game-thread task keeps only the known NPCs that are loaded in exactly
        // argLoadGeneration with exactly their known provenance.
        BindingCapture captureBindings(std::uint32_t argLoadGeneration, std::chrono::milliseconds argWait) override;

        // Refuses an unsupported type, a set stop flag or a passed start deadline without any
        // game work. Otherwise runs checkAndPerform() in one bounded game-thread task. Only a
        // certain outcome is COMPLETED or FAILED: a task that started but did not finish, or
        // threw part-way, is UNKNOWN.
        ActionExecution execute(const ActionCommand& argCommand, std::chrono::steady_clock::time_point argStartDeadline,
            std::chrono::milliseconds argWait, const ActionStopFlag& argStop) override;

    private:
        // Game thread: the final checks, in order, then the world's handler. The stop, deadline,
        // context and load checks are repeated after actor resolution, immediately before
        // perform(); only the narrow window between that last check and perform() is not
        // covered. Every argument is a copy owned by the task, so a task that runs after the
        // worker gave up reads nothing of the worker's.
        static ActionExecution checkAndPerform(GameContext& argContext, ActionWorld& argWorld, const ActionCommand& argCommand,
            std::chrono::steady_clock::time_point argStartDeadline, const ActionStopFlag& argStop);

        // Game thread: the known NPCs that are loaded now with exactly their known provenance,
        // or LOAD_CHANGED when the game is no longer in argLoadGeneration.
        static BindingCapture readBindings(ActionWorld& argWorld, std::uint32_t argLoadGeneration);

        GameTaskDispatcher& memberTasks;
        GameContext&        memberContext;
        ActionWorld&        memberWorld;
    };
}
