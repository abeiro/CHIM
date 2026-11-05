// Plugin log setup. See Log.h.

#include "core/Log.h"

#include <spdlog/sinks/basic_file_sink.h>

#include <filesystem>
#include <memory>
#include <system_error>

namespace chim {
    bool Log::open() {
        // SKSE knows the per-user log folder (Documents/My Games/Skyrim Special Edition/SKSE).
        const auto logDirectory = SKSE::log::log_directory();
        if (!logDirectory) {
            return false;
        }

        // The previous session's log is kept as chim.log.1 (replacing the one before it), so a crash
        // can still be read after the game is started again. A failed move only loses that copy.
        const auto logPath = *logDirectory / LOG_FILE_NAME;
        auto       previousPath = logPath;
        previousPath += PREVIOUS_LOG_SUFFIX;
        std::error_code moveError;
        if (std::filesystem::exists(logPath, moveError)) {
            std::filesystem::remove(previousPath, moveError);
            std::filesystem::rename(logPath, previousPath, moveError);
        }

        try {
            auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath.string(), true);
            auto logger = std::make_shared<spdlog::logger>("chim", std::move(sink));
            // Flush every line, so the log is complete even if the game crashes right after.
            logger->flush_on(spdlog::level::info);
            logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [%t] %v");
            spdlog::set_default_logger(std::move(logger));
            if (moveError) {
                spdlog::warn("log_rotate_failed error={}", moveError.message());
            }
        } catch (const spdlog::spdlog_ex&) {
            return false;
        }
        return true;
    }
}
