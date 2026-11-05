// Decides, for SaveState, who settles the one save/load request out: its answer task on the game
// thread or a report that the answer cannot get there. Each request is claimed once with the epoch
// it was sent in; whichever side takes the claim first settles it and the other side is ignored.
// Kept free of game and network code so the arbitration can be driven by a test program.

#pragma once

#include <cstdint>
#include <mutex>
#include <optional>

namespace chim {
    // One small record under one lock. Any thread may call reportLost(); every other method runs on
    // the game thread. No method calls out while holding the lock.
    class AnswerDelivery {
    public:
        // The request out, or one whose answer was lost, with the epoch it was sent in.
        struct Claim {
            std::uint64_t id = 0;
            std::uint64_t epoch = 0;
        };

        // Game thread, before the request is queued: argId becomes the one request out. A request
        // still open was given up on by SaveSync and is dropped; its late callbacks are then stale.
        void open(std::uint64_t argId, std::uint64_t argEpoch) {
            std::lock_guard lock(mutex);
            current = Claim{argId, argEpoch};
        }

        // Game thread: takes the claim of argId for its answer, queue refusal or settlement. False
        // when argId is not the request out (already settled, lost or stale): the caller ignores it.
        bool retire(std::uint64_t argId) {
            std::lock_guard lock(mutex);
            if (!current || current->id != argId) {
                return false;
            }
            current.reset();
            return true;
        }

        // Game thread, after SaveSync gave up whatever was out (exception settlement): nothing is
        // open or lost any more, so every later callback or loss report of it is ignored.
        void retireAll() {
            std::lock_guard lock(mutex);
            current.reset();
            lost.reset();
        }

        // Any thread: the answer to argId cannot reach the game thread. Takes the claim only while
        // argId is still open, and returns it with its original epoch so the caller may revoke that
        // epoch alone; nullopt for a settled, stale or unknown request.
        std::optional<Claim> reportLost(std::uint64_t argId) {
            std::lock_guard lock(mutex);
            if (!current || current->id != argId) {
                return std::nullopt;
            }
            // Only one request is open at a time, so a lost one still waiting here was already given
            // up on by SaveSync when this one was opened; replacing it loses nothing.
            lost = current;
            current.reset();
            return lost;
        }

        // Game thread: hands out a recorded loss once.
        std::optional<Claim> takeLost() {
            std::lock_guard lock(mutex);
            auto claim = lost;
            lost.reset();
            return claim;
        }

        // Any thread: a loss waits for the game thread.
        bool hasLost() const {
            std::lock_guard lock(mutex);
            return lost.has_value();
        }

    private:
        mutable std::mutex   mutex;
        std::optional<Claim> current;
        std::optional<Claim> lost;
    };
}
