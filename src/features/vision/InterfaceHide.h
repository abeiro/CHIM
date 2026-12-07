// Hides Skyrim's own interface (HUD, compass, crosshair, subtitles: what the console's "tm" toggles) while a
// Soulgaze frame is taken, so the picture shows the scene and not the menus.
#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>

namespace chim {
    class InterfaceHide {
    public:
        // Worker only. Hides the interface on the game thread, waits for frames drawn without it, captures the
        // window and queues the interface back, also when the capture throws or is stopped. Without a task
        // interface it captures as before, with the interface shown.
        static std::optional<std::string> capture(const SKSE::TaskInterface* argTasks, std::uintptr_t argWindow, std::uint64_t argEpoch,
                                                  std::stop_token argStop);

    private:
        // Game thread. Takes one hold; the first hold hides the interface if it is shown.
        static void hide();
        // Game thread. Drops one hold; the last one shows the interface again if this class hid it.
        static void restore();

        static inline std::mutex mutex;
        static inline int holds = 0;
        static inline bool hiddenHere = false;
    };
}
