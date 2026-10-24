// Bounded game-thread captures and executions for native actions (see ActionBridge.h).

#include "features/actions/ActionBridge.h"

#include <algorithm>
#include <utility>

namespace chim {
    namespace {
        // A FAILED execution: certain that nothing acted.
        ActionExecution notRun(const char* argCode, const char* argMessage) {
            return { ExecutionStatus::FAILED, argCode, argMessage };
        }

        // True when argFound is exactly the registered binding.
        bool sameBinding(const ActionBinding& argFound, const ActionBinding& argRegistered) {
            return argFound.rid == argRegistered.rid && argFound.plugin == argRegistered.plugin && argFound.localFormId == argRegistered.localFormId;
        }

        // Game thread: true while the action may still start, meaning the stop flag is clear, the
        // start deadline has not passed, the context is exactly the claimed client, revision and
        // load, and the game is in that load. Otherwise argRefusal is the certain FAILED.
        bool mayStart(GameContext& argContext, ActionWorld& argWorld, const ActionCommand& argCommand,
            std::chrono::steady_clock::time_point argStartDeadline, const ActionStopFlag& argStop, ActionExecution& argRefusal) {
            if (!argStop || argStop->load()) {
                argRefusal = notRun("WORKER_STOPPING", "the client was stopping before the action started");
                return false;
            }
            if (std::chrono::steady_clock::now() >= argStartDeadline) {
                argRefusal = notRun("START_DEADLINE_PASSED", "the game started the action too late");
                return false;
            }
            const auto now = argContext.snapshot();
            if (!now.ready || now.clientId != argCommand.clientId || now.revision != argCommand.contextRevision ||
                now.loadGeneration != argCommand.loadGeneration) {
                argRefusal = notRun("CONTEXT_CHANGED", "the game context changed before the action started");
                return false;
            }
            if (!argWorld.loadCurrent(argCommand.loadGeneration)) {
                argRefusal = notRun("GAME_NOT_READY", "the game is not loaded in the claimed load or a menu blocks it");
                return false;
            }
            return true;
        }
    }

    // Nothing runs until a capture or an execution is requested.
    ActionBridge::ActionBridge(GameTaskDispatcher& argTasks, GameContext& argContext, ActionWorld& argWorld) :
        memberTasks(argTasks), memberContext(argContext), memberWorld(argWorld) {}

    // The world alone decides what is implemented.
    std::vector<std::string> ActionBridge::capabilities() {
        return memberWorld.capabilities();
    }

    // A world with no handler offers nothing, so no game task is queued for it. The task copies
    // the load generation and reaches only the world, which outlives it.
    BindingCapture ActionBridge::captureBindings(std::uint32_t argLoadGeneration, std::chrono::milliseconds argWait) {
        BindingCapture capture;
        if (memberWorld.capabilities().empty()) {
            return capture;
        }
        auto* world = &memberWorld;
        const auto read = [world, argLoadGeneration]() {
            return readBindings(*world, argLoadGeneration);
        };
        switch (memberTasks.run(read, argWait, capture)) {
        case GameTaskStatus::DONE:
            return capture;
        case GameTaskStatus::NOT_RUN:
            // Abandoned before it started, so the worker may try once more.
            capture = {};
            capture.errorCode = "CAPTURE_TIMEOUT";
            return capture;
        case GameTaskStatus::BUSY:
            capture = {};
            capture.errorCode = "GAME_TASK_BUSY";
            return capture;
        case GameTaskStatus::SCHEDULE_FAILED:
            capture = {};
            capture.errorCode = "GAME_TASK_UNAVAILABLE";
            return capture;
        default:
            capture = {};
            capture.errorCode = "CAPTURE_FAILED";
            return capture;
        }
    }

    // Checks that need no game run first, on the worker, so a refused action never queues a
    // task. The wait is cut to the start deadline, so an abandoned task is never started late
    // by this call. The task copies the command, the deadline and the shared stop flag; the
    // context and the world outlive it. Mapping: abandoned before starting, busy or never
    // queued is a certain FAILED; started but unfinished, or threw part-way, is UNKNOWN.
    ActionExecution ActionBridge::execute(const ActionCommand& argCommand, std::chrono::steady_clock::time_point argStartDeadline,
        std::chrono::milliseconds argWait, const ActionStopFlag& argStop) {
        const auto capabilities = memberWorld.capabilities();
        if (std::find(capabilities.begin(), capabilities.end(), ActionProtocol::capabilityName(argCommand.request.type)) == capabilities.end()) {
            return notRun("UNSUPPORTED_ACTION", "this client has no handler for the action type");
        }
        if (!argStop || argStop->load()) {
            return notRun("WORKER_STOPPING", "the client was stopping before the action started");
        }
        const auto window = std::chrono::duration_cast<std::chrono::milliseconds>(argStartDeadline - std::chrono::steady_clock::now());
        if (window <= std::chrono::milliseconds(0)) {
            return notRun("START_DEADLINE_PASSED", "the action could no longer start in time");
        }
        const auto wait = (std::min)(argWait, window);

        auto* context = &memberContext;
        auto* world = &memberWorld;
        const auto task = [context, world, command = argCommand, argStartDeadline, stop = argStop]() {
            return checkAndPerform(*context, *world, command, argStartDeadline, stop);
        };
        ActionExecution execution;
        switch (memberTasks.run(task, wait, execution)) {
        case GameTaskStatus::DONE:
            return execution;
        case GameTaskStatus::NOT_RUN:
            return notRun("GAME_THREAD_TIMEOUT", "the game did not start the action before its start deadline");
        case GameTaskStatus::BUSY:
            return notRun("GAME_TASK_BUSY", "another game task was still queued");
        case GameTaskStatus::SCHEDULE_FAILED:
            return notRun("GAME_TASK_UNAVAILABLE", "the action could not be queued for the game");
        default:
            return {};
        }
    }

    // The order matters: stop and deadline first, so a task that starts late or after a stop
    // touches nothing in the game; then the exact context, the load and both actors. The start
    // checks run again after the actors are resolved, because the connection thread can change
    // the context or set the stop flag meanwhile. A failed check is a certain FAILED with its
    // own code. Known limit: the last check and perform() are not atomic with the connection
    // thread, so a change in that narrow window is not seen here; the result post re-checks
    // the client and load before anything is sent.
    ActionExecution ActionBridge::checkAndPerform(GameContext& argContext, ActionWorld& argWorld, const ActionCommand& argCommand,
        std::chrono::steady_clock::time_point argStartDeadline, const ActionStopFlag& argStop) {
        ActionExecution refusal;
        if (!mayStart(argContext, argWorld, argCommand, argStartDeadline, argStop, refusal)) {
            return refusal;
        }
        ActionBinding found;
        if (argWorld.loadedActor(argCommand.actor.rid, found) != nullptr) {
            return notRun("ACTOR_UNAVAILABLE", "the actor is not a loaded, available NPC");
        }
        if (!sameBinding(found, argCommand.actor)) {
            return notRun("ACTOR_PROVENANCE_MISMATCH", "the actor is not the NPC registered for this rid");
        }
        found = {};
        if (argWorld.loadedActor(argCommand.target.rid, found) != nullptr) {
            return notRun("TARGET_UNAVAILABLE", "the target is not a loaded, available NPC");
        }
        if (!sameBinding(found, argCommand.target)) {
            return notRun("TARGET_PROVENANCE_MISMATCH", "the target is not the NPC registered for this rid");
        }
        if (!mayStart(argContext, argWorld, argCommand, argStartDeadline, argStop, refusal)) {
            return refusal;
        }
        return argWorld.perform(argCommand);
    }

    // At most MAX_BINDING_CANDIDATES known NPCs are examined; one that is not loaded now or no
    // longer has exactly its known provenance is left out, never replaced.
    BindingCapture ActionBridge::readBindings(ActionWorld& argWorld, std::uint32_t argLoadGeneration) {
        BindingCapture capture;
        if (!argWorld.loadCurrent(argLoadGeneration)) {
            capture.errorCode = "LOAD_CHANGED";
            return capture;
        }
        const auto known = argWorld.knownBindings();
        const auto count = (std::min)(known.size(), ActionProtocol::MAX_BINDING_CANDIDATES);
        for (std::size_t i = 0; i < count; ++i) {
            ActionBinding found;
            if (argWorld.loadedActor(known[i].rid, found) == nullptr && sameBinding(found, known[i])) {
                capture.bindings.push_back(std::move(found));
            }
        }
        return capture;
    }
}
