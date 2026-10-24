// chim_probe only, never compiled into chim.dll: an explicit, clearly labelled simulation of
// the game side of native actions, so the full register, claim, execute and result flow can
// be checked against a loopback test server without Skyrim. It runs the real ActionBridge and
// GameTaskDispatcher; only the world and the game thread are stand-ins. The NPCs come from a
// fixture file of exactly two server-known characters, and every completed outcome says
// SIMULATED, because nothing was done in a game.

#pragma once

#include "context.h"
#include "features/actions/ActionBridge.h"
#include "skyrim/GameTaskDispatcher.h"
#include "transport.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace chim {
    // Reads the simulation fixture and the loopback rule. Holds no state.
    class ActionFixture {
    public:
        // The fixture lists exactly this many NPCs: an actor and a target.
        static constexpr std::size_t BINDING_COUNT = 2;
        // A fixture larger than this is refused.
        static constexpr std::size_t MAX_FILE_BYTES = 4096;

        // Reads argPath: one NPC per line as "<rid> <local form ID> <plugin file name>", with
        // the rid as 8 hex digits, the local form ID as 1-6 hex digits and the plugin as the
        // rest of the line. Blank lines and lines starting with # are skipped. Returns an empty
        // string and fills argOut, or the reason the file was refused.
        static std::string load(const std::string& argPath, std::vector<ActionBinding>& argOut);

        // True for "http://127.0.0.1:<port>", "http://localhost:<port>" and "http://[::1]:<port>".
        static bool isLoopbackBase(const std::string& argHttpBase);
    };

    // The stand-in for Skyrim's game thread: one thread that runs queued tasks in order. At
    // most MAX_QUEUED wait; more are refused, as a full game queue would be.
    class SimulatedGameThread {
    public:
        // Tasks waiting at once; the dispatcher queues only one at a time.
        static constexpr std::size_t MAX_QUEUED = 2;

        SimulatedGameThread() = default;
        // Stops and joins the thread.
        ~SimulatedGameThread();

        SimulatedGameThread(const SimulatedGameThread&) = delete;
        SimulatedGameThread& operator=(const SimulatedGameThread&) = delete;

        // Starts the thread; false when it cannot be created.
        bool start();

        // Joins the thread after it has run every task still queued. Each task's own guard
        // decides whether its body runs, so a task the worker abandoned does nothing.
        void stop();

        // Any thread: queues argTask, or returns false when stopped or full.
        bool schedule(std::function<void()> argTask);

    private:
        // Runs queued tasks until stopped and the queue is empty.
        void run();

        std::mutex                        memberMutex;
        std::condition_variable           memberCv;
        std::deque<std::function<void()>> memberTasks;
        bool                              memberStopping = false;
        std::thread                       memberThread;
    };

    // ActionWorld over the fixture: both catalogue capabilities, the fixture NPCs always
    // loaded with their fixture provenance in one fixed load, and a handler that does nothing
    // but report a completed outcome labelled SIMULATED.
    class SimulatedActionWorld final : public ActionWorld {
    public:
        // Keeps the fixture NPCs, the probe's fixed load generation and the log.
        SimulatedActionWorld(std::vector<ActionBinding> argBindings, std::uint32_t argLoadGeneration, Log& argLog);

        // action.follow.v1 and action.look_at.v1.
        std::vector<std::string> capabilities() const override;
        // True only for the probe's one load.
        bool loadCurrent(std::uint32_t argLoadGeneration) override;
        // The fixture NPCs.
        std::vector<ActionBinding> knownBindings() override;
        // A fixture NPC by rid, or NOT_IN_FIXTURE.
        const char* loadedActor(std::uint32_t argRid, ActionBinding& argOut) override;
        // Logs action_simulated and reports a completed outcome whose message says SIMULATED.
        ActionExecution perform(const ActionCommand& argCommand) override;

    private:
        const std::vector<ActionBinding> memberBindings;
        const std::uint32_t              memberLoadGeneration;
        Log&                             memberLog;
    };

    // Owns the simulated world, game thread, dispatcher and bridge in the order they must be
    // destroyed: the bridge and dispatcher first, then the game thread (joined), then the
    // world it reads. The context must outlive this object.
    class ActionSimulation {
    public:
        // After a game task starts, it is waited for this much longer, as in the plugin.
        static constexpr auto TASK_GRACE = std::chrono::milliseconds(1000);

        // Builds the parts; nothing runs until start().
        ActionSimulation(GameContext& argContext, Log& argLog, std::vector<ActionBinding> argBindings, std::uint32_t argLoadGeneration);

        // Starts the simulated game thread; false when it cannot be created.
        bool start() { return memberGameThread.start(); }
        // Joins the simulated game thread. Call after RequestHandler::stop().
        void stop() { memberGameThread.stop(); }
        // The adapter to pass to RequestHandler::setActions().
        ActionSource& source() { return memberBridge; }

    private:
        SimulatedActionWorld memberWorld;
        SimulatedGameThread  memberGameThread;
        GameTaskDispatcher   memberTasks;
        ActionBridge         memberBridge;
    };
}
