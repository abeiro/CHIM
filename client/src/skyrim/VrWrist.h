#pragma once

#include <string_view>

namespace chim {
    // A passive display. Only samples() runs outside the game thread.
    class VrWrist {
    public:
        static void samples(std::string_view argPcm);
        static void poll();
        static void hide();
    };
}
