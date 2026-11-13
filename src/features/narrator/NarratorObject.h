// Binds one private narrator entry to one exact object reference and checks that the player can address it.
// The binding names the reference and its base by plugin and local ID, or a runtime (FF) reference by its full
// ID. It is never matched by base, name or position, so two identical copies always stay separate objects.
#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace chim {
    // Every method reads engine objects, so each one runs on the game's main thread and refuses work
    // elsewhere. Only plain IDs leave this class; no engine pointer is kept or handed to another thread.
    class NarratorObject {
    public:
        // Runtime FormIDs of the located object, plain data that event callbacks on any thread may compare.
        struct Located {
            std::uint32_t reference = 0;
            std::uint32_t base = 0;
        };

        // Reads the reference under the crosshair as {ref_plugin, ref_id, base_plugin, base_id}. Returns null
        // and sets argReason when there is no usable single object there.
        static nlohmann::json capture(std::string& argReason);

        // Finds the exact bound reference and confirms the player can address it now: it is under the
        // crosshair, or the player holds it as the one count-1 inventory entry that names it.
        static std::optional<Located> locate(const nlohmann::json& argBinding);
    };
}
