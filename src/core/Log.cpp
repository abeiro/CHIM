// Plugin log setup. See Log.h.

#include "core/Log.h"

#include <spdlog/sinks/basic_file_sink.h>

#include <memory>

namespace chim {
    bool Log::open() {
        // SKSE knows the per-user log folder (Documents/My Games/Skyrim Special Edition/SKSE).
        const auto logDirectory = SKSE::log::log_directory();
        if (!logDirectory) {
            return false;
        }

        try {
            auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>((*logDirectory / "chim.log").string(), true);
            auto logger = std::make_shared<spdlog::logger>("chim", std::move(sink));
            // Flush every line, so the log is complete even if the game crashes right after.
            logger->flush_on(spdlog::level::info);
            logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [%t] %v");
            spdlog::set_default_logger(std::move(logger));
        } catch (const spdlog::spdlog_ex&) {
            return false;
        }
        return true;
    }
}
