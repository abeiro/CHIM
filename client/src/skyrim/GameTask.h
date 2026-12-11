// Queues CHIM work as an SKSE task and marks the thread while that work runs. SKSE runs its tasks in
// its own game-safe dispatch, but on some setups (seen on 1.6.1170) that dispatch runs on an engine job
// thread that is not Main::threadID, and the thread changes from frame to frame. A thread-id test alone
// then refuses every queued task, and a task that queued itself again on that refusal froze the game.
// ActorCondition::onMainThread() accepts a thread that is running one of these tasks.

#pragma once

#include <functional>
#include <utility>

namespace chim {
    // Queues work through the SKSE task interface and marks it while it runs.
    class GameTask {
    public:
        // Queues argWork. Nothing is queued when argTasks is null.
        static void add(const SKSE::TaskInterface* argTasks, std::function<void()> argWork) {
            if (!argTasks || !argWork) {
                return;
            }
            argTasks->AddTask([work = std::move(argWork)]() {
                const Scope scope;
                work();
            });
        }

        // Runs argWork now, marked like a queued task. For work another host already delivered as a game task.
        static void run(const std::function<void()>& argWork) {
            const Scope scope;
            argWork();
        }

        // True while this thread runs a task queued through add() or run().
        static bool isRunning() {
            return running;
        }

    private:
        // Sets the mark for one task and restores the outer value, also when the work throws.
        class Scope {
        public:
            Scope() : outer(running) {
                running = true;
            }
            ~Scope() {
                running = outer;
            }
            Scope(const Scope&) = delete;
            Scope& operator=(const Scope&) = delete;

        private:
            bool outer;
        };

        static inline thread_local bool running = false;
    };
}
