// HeadTracking implementation. See HeadTracking.h.

#include "features/speech/HeadTracking.h"

#include "features/speech/SpeakerManager.h"
#include "skyrim/GameTask.h"
#include "skyrim/Papyrus.h"

#include <algorithm>
#include <limits>
#include <vector>

namespace chim {
    void HeadTracking::lookAt(RE::Actor* argNpc, RE::Actor* argTarget) {
        // 1. Only a loaded, living NPC is turned, and never toward itself.
        // 2. A pending release is called off. The head is turned only when the target changed, so the
        //    lines of one exchange leave it where it is; each turn gets a new token for the Papyrus check.
        if (!argNpc || !argTarget || argNpc == argTarget || argNpc->IsPlayerRef() || !argNpc->Is3DLoaded() || argNpc->IsDead()) {
            return;
        }
        const auto   npcId = argNpc->GetFormID();
        const auto   targetId = argTarget->GetFormID();
        std::int32_t token = 0;
        {
            std::lock_guard lock(mutex);
            auto entry = tracked.find(npcId);
            if (entry != tracked.end()) {
                entry->second.releaseAt.reset();
                if (entry->second.targetId == targetId) {
                    return;
                }
            } else if (tracked.size() >= MAX_TRACKED) {
                spdlog::warn("head_tracking_refused reason=too_many_tracked actor={:08X} count={}", npcId, tracked.size());
                return;
            } else {
                entry = tracked.emplace(npcId, Tracked{}).first;
            }
            nextToken = nextToken == std::numeric_limits<std::int32_t>::max() ? 1 : nextToken + 1;
            token = nextToken;
            entry->second.targetId = targetId;
            entry->second.token = token;
        }
        Papyrus::lookAtTracked(argNpc, argTarget, token);
        spdlog::debug("head_tracking_set actor={:08X} target={:08X} token={}", npcId, targetId, token);
    }

    void HeadTracking::releaseLater(RE::FormID argActorId, float argSeconds) {
        // 1. Without a delay the look-at ends now. 2. Otherwise the release time is stored and the timer
        //    thread, started on first use, is woken for it. Without the timer it ends now, never stuck.
        if (argSeconds <= 0.0f) {
            release(argActorId);
            return;
        }
        bool timerStarted = true;
        {
            std::lock_guard lock(mutex);
            const auto entry = tracked.find(argActorId);
            if (entry == tracked.end()) {
                return;
            }
            if (!timer) {
                try {
                    timer = new std::thread(&HeadTracking::runTimer);
                } catch (const std::system_error& argError) {
                    spdlog::error("head_tracking_timer_failed code={}", argError.code().value());
                    timerStarted = false;
                }
            }
            if (timerStarted) {
                entry->second.releaseAt = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(argSeconds));
            }
        }
        if (!timerStarted) {
            release(argActorId);
            return;
        }
        timerWake.notify_all();
    }

    void HeadTracking::release(RE::FormID argActorId) {
        // The entry is taken out under the lock, so its token stops being current before the clear is queued.
        {
            std::lock_guard lock(mutex);
            if (tracked.erase(argActorId) == 0) {
                return;
            }
        }
        timerWake.notify_all();
        auto* actor = RE::TESForm::LookupByID<RE::Actor>(argActorId);
        if (actor && !actor->IsPlayerRef() && actor->Is3DLoaded()) {
            Papyrus::clearLookAt(actor);
        }
        spdlog::debug("head_tracking_released actor={:08X}", argActorId);
    }

    void HeadTracking::forgetAll(const char* argReason) {
        // The old game's actors are not touched: the load replaces them and their head tracking.
        std::size_t count = 0;
        {
            std::lock_guard lock(mutex);
            count = tracked.size();
            tracked.clear();
        }
        timerWake.notify_all();
        if (count != 0) {
            spdlog::info("head_tracking_forgotten count={} reason={}", count, argReason);
        }
    }

    bool HeadTracking::isCurrent(RE::FormID argActorId, std::int32_t argToken) {
        // A released, retargeted or forgotten NPC no longer matches its old token.
        std::lock_guard lock(mutex);
        const auto entry = tracked.find(argActorId);
        return entry != tracked.end() && entry->second.token == argToken;
    }

    void HeadTracking::releaseDue() {
        // Due NPCs are taken out under the lock; their look-at is cleared after it. An NPC turned again
        // since the timer looked has no release time any more and stays.
        std::vector<RE::FormID> due;
        {
            std::lock_guard lock(mutex);
            releaseQueued = false;
            const auto now = Clock::now();
            for (auto entry = tracked.begin(); entry != tracked.end();) {
                if (entry->second.releaseAt && *entry->second.releaseAt <= now) {
                    due.push_back(entry->first);
                    entry = tracked.erase(entry);
                } else {
                    ++entry;
                }
            }
        }
        timerWake.notify_all();
        for (const auto actorId : due) {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorId);
            if (actor && !actor->IsPlayerRef() && actor->Is3DLoaded()) {
                Papyrus::clearLookAt(actor);
            }
            spdlog::debug("head_tracking_released_after_idle actor={:08X}", actorId);
        }
    }

    void HeadTracking::runTimer() {
        // 1. Sleeps until the earliest release time. 2. Asks the speaker, without this lock held, which due
        //    NPCs still have a line waiting, and postpones those. 3. Queues one releaseDue for the rest.
        std::unique_lock lock(mutex);
        while (true) {
            auto earliest = Clock::time_point::max();
            for (const auto& [actorId, entry] : tracked) {
                if (entry.releaseAt) {
                    earliest = std::min(earliest, *entry.releaseAt);
                }
            }
            if (earliest == Clock::time_point::max()) {
                timerWake.wait(lock);
                continue;
            }
            if (Clock::now() < earliest) {
                timerWake.wait_until(lock, earliest);
                continue;
            }
            if (releaseQueued) {
                timerWake.wait_for(lock, RELEASE_RETRY);
                continue;
            }
            std::vector<RE::FormID> due;
            for (const auto& [actorId, entry] : tracked) {
                if (entry.releaseAt && *entry.releaseAt <= Clock::now()) {
                    due.push_back(actorId);
                }
            }
            lock.unlock();
            std::vector<RE::FormID> waiting;
            for (const auto actorId : due) {
                if (SpeakerManager::get().hasLineFor(actorId)) {
                    waiting.push_back(actorId);
                }
            }
            lock.lock();
            for (const auto actorId : waiting) {
                if (const auto entry = tracked.find(actorId); entry != tracked.end() && entry->second.releaseAt) {
                    entry->second.releaseAt = Clock::now() + RELEASE_RETRY;
                }
            }
            if (waiting.size() == due.size()) {
                continue;
            }
            const auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) {
                timerWake.wait_for(lock, RELEASE_RETRY);
                continue;
            }
            releaseQueued = true;
            GameTask::add(tasks, []() { releaseDue(); });
        }
    }
}
