// Runs one bounded task on the Skyrim game thread on behalf of a worker thread and
// waits a limited time for its result. The game thread never waits for the worker.
// The actual queueing is supplied by the caller (the plugin passes an SKSE task
// interface adapter), so this header has no CommonLibSSE dependency.

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace chim {
    enum class GameTaskStatus {
        DONE,
        BUSY,             // another task is still queued
        SCHEDULE_FAILED,  // nothing was scheduled
        NOT_RUN,          // timed out before the game thread started it; it will never run its body
        THREW,            // the body, or handing its result back, threw on the game thread
        UNKNOWN           // the game thread started it but it did not finish within the grace period
    };

    // Allows at most one game-thread task to be queued at a time across all workers.
    // A task that times out before it starts is abandoned and never runs its body; a
    // task that has already started is waited for a short grace period, because it
    // can no longer be revoked. The queued flag is released only by the task itself
    // (or when nothing was queued), so a second task cannot pile up behind a slow one.
    class GameTaskDispatcher {
    public:
        // Queues argTask for the game thread. Returns false when no game-thread queue is
        // available; may throw when queueing fails (normally out of memory).
        using Scheduler = std::function<bool(std::function<void()>)>;

        // Called when the result slot cannot be allocated or the scheduler threw, with a
        // short task name. It must not throw.
        using FailureReporter = void (*)(const char* argTask) noexcept;

        // Stores the scheduler, the failure reporter and the grace period. The queued
        // flag is shared with queued tasks so it stays valid if a task outlives the dispatcher.
        GameTaskDispatcher(Scheduler argScheduler, FailureReporter argReporter, std::chrono::milliseconds argGrace) :
            memberScheduler(std::move(argScheduler)), memberReporter(argReporter), memberGrace(argGrace),
            memberQueued(std::make_shared<std::atomic<bool>>(false)) {}

        // True while a task is queued or running on the game thread.
        [[nodiscard]] bool busy() const { return memberQueued->load(); }

        // Worker thread: schedules argBody and waits at most argWait (plus the grace period
        // if the body has already started). argOut receives the body's result only on DONE.
        // Everything that can fail (allocation, queueing) happens either before the queued
        // flag is taken or inside a guard that gives it back, so a failure never leaves the
        // dispatcher busy.
        template <class T, class F>
        GameTaskStatus run(F argBody, std::chrono::milliseconds argWait, T& argOut) {
            if (!memberScheduler) {
                return GameTaskStatus::SCHEDULE_FAILED;
            }
            std::shared_ptr<Slot<T>> slot;
            try {
                slot = std::make_shared<Slot<T>>();
            } catch (...) {
                report("game_task");
                return GameTaskStatus::SCHEDULE_FAILED;
            }
            bool expected = false;
            if (!memberQueued->compare_exchange_strong(expected, true)) {
                return GameTaskStatus::BUSY;
            }
            try {
                if (!memberScheduler(makeTask<T>(slot, std::move(argBody)))) {
                    // No queue was available, so nothing will release the flag but us.
                    memberQueued->store(false);
                    return GameTaskStatus::SCHEDULE_FAILED;
                }
            } catch (...) {
                // Nothing was queued, so the flag is free again; the dispatcher reports the failure.
                memberQueued->store(false);
                report("game_task");
                return GameTaskStatus::SCHEDULE_FAILED;
            }
            return waitForResult(*slot, argWait, argOut);
        }

    private:
        // Slot states: the task claims QUEUED -> RUNNING before doing anything, the
        // worker claims QUEUED -> ABANDONED on timeout. Exactly one of the two wins.
        static constexpr int QUEUED = 0;
        static constexpr int RUNNING = 1;
        static constexpr int ABANDONED = 2;

        // Shared by the worker and the task, and owned by both, so a task that runs
        // after the worker gave up still touches valid memory.
        template <class T>
        struct Slot {
            std::mutex              mutex;
            std::condition_variable done;
            std::atomic<int>        state{ QUEUED };
            bool                    finished = false;
            bool                    threw = false;
            std::optional<T>        result;
        };

        // Gives the queued flag back when the game-thread task ends, however it ends.
        class QueuedRelease {
        public:
            // Takes shared ownership of the flag the task must release.
            explicit QueuedRelease(std::shared_ptr<std::atomic<bool>> argQueued) noexcept : memberQueued(std::move(argQueued)) {}

            // Releases the flag; runs on every exit path of the task.
            ~QueuedRelease() { memberQueued->store(false); }

            // Not copyable: a copy would release the flag a second time.
            QueuedRelease(const QueuedRelease&) = delete;
            QueuedRelease& operator=(const QueuedRelease&) = delete;

        private:
            std::shared_ptr<std::atomic<bool>> memberQueued;
        };

        // Builds the game-thread callback. It runs the body only if the worker has not
        // abandoned the slot, hands the result back under the slot lock and always
        // releases the queued flag. No exception leaves the callback, because it runs
        // inside the game's task loop; a failed body or result hand-off is reported to
        // the waiting worker as THREW.
        template <class T, class F>
        std::function<void()> makeTask(std::shared_ptr<Slot<T>> argSlot, F argBody) {
            return [slot = std::move(argSlot), body = std::move(argBody), queued = memberQueued]() {
                QueuedRelease release(queued);
                int           expected = QUEUED;
                if (!slot->state.compare_exchange_strong(expected, RUNNING)) {
                    return;
                }
                try {
                    std::optional<T> result;
                    bool             threw = false;
                    try {
                        result.emplace(body());
                    } catch (...) {
                        threw = true;
                    }
                    {
                        std::lock_guard lock(slot->mutex);
                        try {
                            if (!threw) {
                                slot->result = std::move(result);
                            }
                        } catch (...) {
                            threw = true;
                        }
                        slot->threw = threw;
                        slot->finished = true;
                    }
                    slot->done.notify_all();
                } catch (...) {
                    // The slot lock could not be taken; the worker reports UNKNOWN after its grace period.
                }
            };
        }

        // Worker thread: waits for the task, abandons it if it never started, and gives
        // a started task the grace period before reporting UNKNOWN.
        template <class T>
        GameTaskStatus waitForResult(Slot<T>& argSlot, std::chrono::milliseconds argWait, T& argOut) {
            std::unique_lock lock(argSlot.mutex);
            bool             finished = argSlot.done.wait_for(lock, argWait, [&]() { return argSlot.finished; });
            if (!finished) {
                int expected = QUEUED;
                if (argSlot.state.compare_exchange_strong(expected, ABANDONED)) {
                    return GameTaskStatus::NOT_RUN;
                }
                finished = argSlot.done.wait_for(lock, memberGrace, [&]() { return argSlot.finished; });
                if (!finished) {
                    return GameTaskStatus::UNKNOWN;
                }
            }
            if (argSlot.threw || !argSlot.result) {
                return GameTaskStatus::THREW;
            }
            argOut = std::move(*argSlot.result);
            return GameTaskStatus::DONE;
        }

        // Passes a scheduling failure to the reporter, if one was supplied.
        void report(const char* argTask) const noexcept {
            if (memberReporter) {
                memberReporter(argTask);
            }
        }

        Scheduler                          memberScheduler;
        FailureReporter                    memberReporter;
        std::chrono::milliseconds          memberGrace;
        std::shared_ptr<std::atomic<bool>> memberQueued;
    };
}
