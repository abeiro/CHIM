// The SKSE task interface as the GameTaskDispatcher scheduler, and the rate-limited
// report for game-thread tasks that could not be queued. One instance is created at
// plugin load and never destroyed.

#pragma once

#include "transport.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>

namespace chim {
    // Owns the enqueue-failure counter. The dispatcher's FailureReporter is a plain
    // function pointer with no user data, so reportEnqueueFailure() reaches the one
    // instance through a private pointer that the constructor sets once, at plugin
    // load before any worker or task exists.
    class SkseTasks {
    public:
        // After a timeout, a game-thread task that has already started is waited
        // for this much longer, because it can no longer be revoked.
        static constexpr auto TASK_GRACE = std::chrono::milliseconds(1000);

        // Plugin load: stores the log and makes this the instance reportEnqueueFailure() uses.
        explicit SkseTasks(Log& argLog);

        // One instance owns the counter; copies would split it.
        SkseTasks(const SkseTasks&) = delete;
        SkseTasks& operator=(const SkseTasks&) = delete;

        // Any thread: the dispatcher's scheduler. Queues argTask through the SKSE task
        // interface, which runs it on the game thread; false when the interface is missing.
        // AddTask may throw (normally out of memory); the dispatcher handles that.
        static bool schedule(std::function<void()> argTask);

        // Any thread, from the catch block after AddTask threw or after the
        // dispatcher's slot allocation failed (task=game_task). The caller keeps
        // its own recovery; this only makes the failure visible. Does nothing
        // before the instance exists.
        static void reportEnqueueFailure(const char* argTask) noexcept;

    private:
        // Counts the failure and writes it, best effort and rate-limited.
        void report(const char* argTask) noexcept;

        static SkseTasks* memberInstance;  // set once at plugin load, never cleared
        Log&              memberLog;
        // Game-thread tasks that could not be queued (AddTask threw, or the
        // dispatcher could not allocate its result slot; normally out of memory).
        // Any thread.
        std::atomic<std::uint32_t> memberFailures{ 0 };
    };
}
