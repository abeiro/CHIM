// SKSE task scheduling and enqueue-failure reporting (see SkseTasks.h).

#include "skyrim/SkseTasks.h"

#include <string>
#include <utility>

namespace chim {
    SkseTasks* SkseTasks::memberInstance = nullptr;

    // Called once, before any worker thread starts, so later readers see the pointer.
    SkseTasks::SkseTasks(Log& argLog) : memberLog(argLog) { memberInstance = this; }

    // Returns false without queueing when SKSE provides no task interface.
    bool SkseTasks::schedule(std::function<void()> argTask) {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return false;
        }
        tasks->AddTask(std::move(argTask));
        return true;
    }

    // Forwards to the instance; nothing can be counted or logged before it exists.
    void SkseTasks::reportEnqueueFailure(const char* argTask) noexcept {
        if (memberInstance) {
            memberInstance->report(argTask);
        }
    }

    // Logging is best effort because it can fail for the same reason, and only
    // the first 16 failures and then every 1024th are written so a lasting
    // failure cannot flood the log.
    void SkseTasks::report(const char* argTask) noexcept {
        const auto count = ++memberFailures;
        if (count > 16 && count % 1024 != 0) {
            return;
        }
        try {
            memberLog.write("game_task_enqueue_failed", std::string("task=") + argTask + " failures=" + std::to_string(count));
        } catch (...) {
            // The log line could not be built or written; the counter above still advanced.
        }
    }
}
