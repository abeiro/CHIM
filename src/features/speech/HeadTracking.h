// Owns the head tracking (Papyrus SetLookAt) that CHIM gives NPCs while they speak AI lines, are spoken
// to, or wait to answer the player. An NPC is turned once, when its first line of an exchange begins,
// and keeps looking while later lines name the same target, so its neck does not move between the
// sentences of one reply. Its look-at is released [Audio] HeadTrackingReleaseSeconds after its last
// line, unless a line naming it is still waiting to be spoken. The player is never turned.

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

namespace chim {
    // Game thread only, except isCurrent, which may be read from any thread.
    class HeadTracking {
    public:
        // Game thread. Turns argNpc toward argTarget unless it already looks at that target, and calls off
        // a pending release. The player, a missing, unloaded or dead NPC, or a missing target is left alone.
        static void lookAt(RE::Actor* argNpc, RE::Actor* argTarget);

        // Game thread. Releases argActorId's look-at after argSeconds unless lookAt is called for it
        // first; with argSeconds <= 0 it is released at once. An actor CHIM does not turn is left alone.
        static void releaseLater(RE::FormID argActorId, float argSeconds);

        // Game thread. Releases argActorId's look-at now, if CHIM turned it.
        static void release(RE::FormID argActorId);

        // Game thread. Forgets every tracked NPC without touching it: before a load or a new game, whose
        // actors are replaced, so a run-time FormID may already name another actor.
        static void forgetAll(const char* argReason);

        // Any thread. True while argToken is the look-at CHIM wants on argActorId now. The Papyrus helper
        // asks before it turns the head, so a late call never turns an NPC that was released meanwhile.
        static bool isCurrent(RE::FormID argActorId, std::int32_t argToken);

    private:
        using Clock = std::chrono::steady_clock;

        // One NPC CHIM turned: the target, the token of that turn, and when it is released, if scheduled.
        struct Tracked {
            RE::FormID                       targetId = 0;
            std::int32_t                     token = 0;
            std::optional<Clock::time_point> releaseAt;
        };

        // Longest wait before the timer checks again on a release task that has not run yet, or on an NPC
        // whose release waited for a queued line.
        static constexpr auto RELEASE_RETRY = std::chrono::seconds(1);
        // Most NPCs tracked at once; a new one past it is not turned, so the map stays bounded.
        static constexpr std::size_t MAX_TRACKED = 64;

        // Game thread: releases the NPCs whose release time has passed and that were not turned again.
        static void releaseDue();

        // Release timer thread: postpones NPCs that still have a line waiting and queues releaseDue on
        // the game thread for the others. It never touches game objects.
        static void runTimer();

        // NPCs are kept by FormID, never by pointer: actors are freed on load.
        static inline std::mutex                               mutex;
        static inline std::unordered_map<RE::FormID, Tracked> tracked;
        static inline std::int32_t                             nextToken = 0;
        static inline std::condition_variable                  timerWake;
        static inline bool                                     releaseQueued = false;
        // Started on the first scheduled release. Heap allocated and never deleted, like VanillaVoiceMute's
        // timer, so no destructor joins it at process exit.
        static inline std::thread* timer = nullptr;
    };
}
