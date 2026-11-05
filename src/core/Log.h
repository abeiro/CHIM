// Plugin log: opens chim.log in the SKSE log folder, keeping the previous session as chim.log.1,
// and installs it as the default spdlog logger, so every module writes with spdlog::info /
// spdlog::warn / spdlog::error.

#pragma once

namespace chim {
    // Owns the setup of the plugin log file.
    class Log {
    public:
        static constexpr auto LOG_FILE_NAME = "chim.log";
        static constexpr auto PREVIOUS_LOG_SUFFIX = ".1";

        // Moves the previous <SKSE log dir>/chim.log to chim.log.1, opens a new chim.log and makes it
        // the default logger. Returns false when the folder is unknown or the file cannot be created.
        static bool open();
    };
}
