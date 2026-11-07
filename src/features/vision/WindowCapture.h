// Encodes one frame from Skyrim's foreground window without changing its renderer.
#pragma once

#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>

namespace chim {
    // Worker only. The window and epoch were frozen on the game thread.
    std::optional<std::string> captureSkyrimWindow(std::uintptr_t argWindow, std::uint64_t argEpoch, std::stop_token argStop);
}
