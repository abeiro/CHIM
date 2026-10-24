// The game side of native actions as the request worker sees it: the plain values an
// action adapter supplies for registration (its capabilities and the NPCs it can bind) and
// the one call that runs a claimed action. The interface has no CommonLibSSE or game
// dependency. No adapter is installed by default, so the client registers nothing and
// never claims an action unless one is passed to RequestHandler::setActions().

#pragma once

#include "features/actions/ActionProtocol.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace chim {
    // Result of one binding capture for a load generation. errorCode is empty when bindings
    // were read in exactly that load; otherwise nothing is registered for the context.
    struct BindingCapture {
        std::string                errorCode;
        std::vector<ActionBinding> bindings;
    };

    // A claimed action as the adapter receives it. It carries no claim token: the token
    // stays with the request worker, which alone reports the result. The client, revision
    // and load are those the claim was sent and accepted in. actor and target are the
    // bindings the server confirmed at registration for exactly the claimed character IDs
    // and rids, so the game thread can re-check both the rid and its placed provenance.
    struct ActionCommand {
        std::string   actionId;
        std::string   clientId;
        std::uint64_t contextRevision = 0;
        std::uint32_t loadGeneration = 0;
        ActionRequest request;
        ActionBinding actor;
        ActionBinding target;
    };

    // Set once the request worker stops. It is shared, so a game-thread task the adapter
    // queued may keep a copy and read it safely even after the worker has gone.
    using ActionStopFlag = std::shared_ptr<const std::atomic<bool>>;

    // What running a claimed action is known to have done.
    enum class ExecutionStatus {
        COMPLETED,  // the command ran; message is optional
        FAILED,     // the command did not run or failed; code and message are required
        UNKNOWN     // the outcome is not known; nothing is reported and the server times it out
    };

    // The outcome of one execution, reported once when it is known.
    struct ActionExecution {
        ExecutionStatus status = ExecutionStatus::UNKNOWN;
        std::string     code;
        std::string     message;
    };

    // Implemented by ActionBridge (ActionBridge.h). Every method is called on the request worker
    // only, one at a time, after RequestHandler::start(). A method that needs the game runs
    // its reads in at most one bounded game-thread task (the GameTaskDispatcher convention: a
    // task not started in time never runs its body), re-checks its fences in that task and
    // returns within its wait plus the dispatcher's grace period. It never starts a thread of
    // its own and never runs a caller's callback on another thread. The adapter must outlive
    // RequestHandler::stop(), and the context publisher that feeds registrations must be
    // stopped before the request handler is destroyed.
    class ActionSource {
    public:
        virtual ~ActionSource() = default;

        // The catalogue capabilities this adapter really implements, for example
        // "action.follow.v1". Unknown names are dropped by the worker.
        virtual std::vector<std::string> capabilities() = 0;

        // Reads the NPCs that may be bound for argLoadGeneration. It must fail with an error
        // code, not return bindings, when the game is no longer in that load, and
        // "CAPTURE_TIMEOUT" when its game-thread task did not run in time (the worker may then
        // try once more for the same context). It offers only NPCs whose exact provenance the
        // server already knows as characters, never an unknown NPC or a guess: the server
        // refuses the whole registration when one binding names no registered character.
        virtual BindingCapture captureBindings(std::uint32_t argLoadGeneration, std::chrono::milliseconds argWait) = 0;

        // Runs one claimed action in at most one game-thread task. The task must not start
        // after argStartDeadline, and the call returns within argWait plus the dispatcher's
        // grace period, with UNKNOWN when a started task has not finished. Before acting, the
        // task re-checks on the game thread that argStop is still false, that the game still
        // has argCommand's client ID, context revision and load generation, and that both rids
        // resolve to loaded actors whose plugin and plugin-local form ID equal argCommand.actor
        // and argCommand.target. A failed re-check is FAILED with a code: nothing ran.
        virtual ActionExecution execute(const ActionCommand& argCommand, std::chrono::steady_clock::time_point argStartDeadline,
            std::chrono::milliseconds argWait, const ActionStopFlag& argStop) = 0;
    };
}
