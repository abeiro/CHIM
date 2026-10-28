// Plugin log: opens chim.log in the SKSE log folder and installs it as the default spdlog logger,
// so every module writes with spdlog::info / spdlog::warn / spdlog::error.

#pragma once

namespace chim {
    // Owns the setup of the plugin log file.
    class Log {
    public:
        // Opens <SKSE log dir>/chim.log, truncating the previous session, and makes it the default
        // logger. Returns false when the folder is unknown or the file cannot be created.
        static bool open();
    };
}
