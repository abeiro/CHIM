// The chat's Soulgaze menu actions that store a look instead of describing a scene: Capture Visual
// Description (the player's current location) and Update Targeted NPC Portrait (the NPC the chat would
// talk to). One frame of the game window is sent to the server's vision/describe route in its manual
// mode; the server describes it, keeps the short text for later replies and never sends it back. The
// frame stays in memory and is never written to disk. The player is told the outcome in a notification.

#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <stop_token>
#include <string>

namespace chim {
    struct DialogueTarget;

    class ManualCapture {
    public:
        // X-Chim-Vision-Mode of the request; the server checks it before anything else.
        static constexpr auto VISION_MODE = "manual";

        // What one capture stores.
        enum class Subject : std::uint8_t {
            Place,
            Portrait,
        };

        static ManualCapture& get();
        // Check the optional still API independently of live UI textures.
        static bool hasActorRenderer();

        // Game thread, once the chat has closed and the game runs again. Place stores the look of the
        // player's current location; Portrait stores the look of argNpc, the NPC noted with its actor
        // pinned when the chat opened, which must still be that actor and be in view. Refusals are told
        // to the player and nothing is captured.
        void start(Subject argSubject, const DialogueTarget* argNpc);
        // Stops a capture or upload in flight; its result is dropped. Safe from any thread.
        void cancel();
        // Any menu opened: a frame being captured could show it, so it is dropped. Safe from any thread.
        void onMenuOpened();
        // True while a frame is being captured or uploaded. Safe from any thread.
        bool isBusy() const { return busy.load(); }

    private:
        ManualCapture() = default;

        // Game thread: tells the player what the server answered for one capture.
        static void report(Subject argSubject, const std::string& argName, int argStatus, const std::string& argType, const std::string& argReason);

        std::atomic_bool busy{false};
        std::mutex       stopMutex;
        std::stop_source stop{std::nostopstate};
    };
}
