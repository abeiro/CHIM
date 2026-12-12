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
        // such as SoulgazeHandoff for the chat, passes it as argExpected with its actor pinned: no capture
        // starts unless that same actor in that same game is still the one who would answer, and the
        // pin is handed on to argDeliver. Such a caller is also told when Soulgaze is busy or blocked;
        // the key stays silent.
        void onKeyDown(Deliver argDeliver, const DialogueTarget* argExpected = nullptr);
        void cancel();
        void onMenuOpened();
        // True while a key-press capture or its description request runs. Safe from any thread.
        bool isBusy() const { return busy.load(); }
        // True when a menu, a CHIM window, a pause or a loading screen covers gameplay (game thread).
        // Background vision uses the same rule, so both take frames of gameplay only.
        static bool inputBlocked();

    private:
        std::atomic_bool busy{false};
        std::mutex stopMutex;
        std::stop_source stop{std::nostopstate};
    };
}
