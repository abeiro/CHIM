// Captures one observation for the listener and load selected by the game thread.
#pragma once

#include "features/dialogue/DialogueRequests.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <stop_token>

namespace chim {
    class Soulgaze {
    public:
        // Called on the game thread with the original target and bounded scene text.
        using Deliver = std::function<void(const DialogueTarget&, const std::string&)>;

        static Soulgaze& get();
        // Starts one capture for the NPC who would answer now. A caller that chose its NPC earlier,
        // such as the CHIM Actions menu, passes it as argExpected: nothing is captured unless that
        // same actor in that same game is still the one who would answer.
        void onKeyDown(Deliver argDeliver, const DialogueTarget* argExpected = nullptr);
        void cancel();
        void onMenuOpened();

    private:
        static bool inputBlocked();
        std::atomic_bool busy{false};
        std::mutex stopMutex;
        std::stop_source stop{std::nostopstate};
    };
}
