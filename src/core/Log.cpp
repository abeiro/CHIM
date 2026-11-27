// Plugin log setup. See Log.h. The files stay in the SKSE log folder and are never uploaded.

#include "core/Log.h"

#include <spdlog/sinks/rotating_file_sink.h>

#include <cstdint>
#include <filesystem>
#include <format>
#include <limits>
#include <memory>
#include <system_error>

namespace chim {
    namespace {
        // True for the short identifiers this log is willing to print.
        bool isToken(std::string_view argValue, std::size_t argMax) {
            if (argValue.empty() || argValue.size() > argMax) {
                return false;
            }
            for (const unsigned char character : argValue) {
                const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
                const bool digit = character >= '0' && character <= '9';
                const bool mark = character == '_' || character == '.' || character == ':' || character == '-' || character == '~';
                if (!letter && !digit && !mark) {
                    return false;
                }
            }
            return true;
        }

        // Copies argKey's text into argTarget when argTarget is empty and the text is a safe token.
        void takeText(std::string& argTarget, const nlohmann::json& argObject, const char* argKey) {
            if (!argTarget.empty() || !argObject.is_object()) {
                return;
            }
            const auto found = argObject.find(argKey);
            if (found == argObject.end()) {
                return;
            }
            if (found->is_string()) {
                const auto& text = found->get_ref<const std::string&>();
                if (isToken(text, 64)) {
                    argTarget = text;
                }
            } else if (found->is_number_integer() && found->is_number_unsigned()) {
                // Unsigned avoids a throw when the JSON integer does not fit in a signed 64-bit id.
                const auto number = found->get<std::uint64_t>();
                if (number > 0 && number <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                    argTarget = std::to_string(number);
                }
            } else if (found->is_number_integer()) {
                const auto number = found->get<std::int64_t>();
                if (number > 0) {
                    argTarget = std::to_string(number);
                }
            }
        }

        // Fills argIds from one object. Later objects do not replace an id already found.
        void takeIds(Log::Correlation& argIds, const nlohmann::json& argObject) {
            takeText(argIds.requestId, argObject, "request_id");
            takeText(argIds.requestId, argObject, "origin_request_id");
            takeText(argIds.messageId, argObject, "message_id");
            takeText(argIds.messageId, argObject, "action_message_id");
            takeText(argIds.chainId, argObject, "chain_id");
            takeText(argIds.sessionId, argObject, "session_id");
        }

        // Looks one level under argKey when that value is an object.
        void takeChild(Log::Correlation& argIds, const nlohmann::json& argBody, const char* argKey) {
            if (!argBody.is_object()) {
                return;
            }
            const auto found = argBody.find(argKey);
            if (found != argBody.end() && found->is_object()) {
                takeIds(argIds, *found);
            }
        }

        // Moves argSource to the same name plus ".1", replacing an older archive. A missing file is skipped.
        bool archiveFile(const std::filesystem::path& argSource, std::error_code& argError) {
            argError.clear();
            if (!std::filesystem::exists(argSource, argError)) {
                argError.clear();
                return false;
            }
            auto archived = argSource;
            archived += Log::PREVIOUS_LOG_SUFFIX;
            std::filesystem::rename(argSource, archived, argError);
            return !argError;
        }
    }

    std::string Log::Correlation::format() const {
        // Dashes keep every boundary line the same shape when an id was not on the message.
        return std::format("request_id={} message_id={} chain_id={} session_id={}", shown(requestId), shown(messageId), shown(chainId), shown(sessionId));
    }

    std::string Log::shown(std::string_view argValue) {
        // Empty stays empty in the sense of "not present". Anything else must be a token or it is dropped.
        if (argValue.empty()) {
            return "-";
        }
        return isToken(argValue, 64) ? std::string(argValue) : std::string("redacted");
    }

    std::string_view Log::transport(std::string_view argUrl) {
        // Match the transports accepted by the clients. Hostnames and paths can contain secrets.
        if (argUrl.starts_with("http://")) {
            return "http";
        }
        if (argUrl.starts_with("https://")) {
            return "https";
        }
        if (argUrl.starts_with("ws://")) {
            return "ws";
        }
        if (argUrl.starts_with("wss://")) {
            return "wss";
        }
        return "unknown";
    }

    Log::Correlation Log::correlation(const nlohmann::json& argBody) {
        // Top-level ids win. One nested object covers socket envelopes that put the ids under data or params.
        Correlation ids;
        takeIds(ids, argBody);
        takeChild(ids, argBody, "data");
        takeChild(ids, argBody, "payload");
        takeChild(ids, argBody, "params");
        return ids;
    }

    std::string Log::answer(const nlohmann::json& argBody) {
        // The shape is enough to tell a refusal from a bad parse. The server's text stays out of the file.
        if (argBody.is_discarded() || argBody.is_null()) {
            return "body_type=none";
        }
        if (argBody.is_array()) {
            return "body_type=array";
        }
        if (argBody.is_string()) {
            return "body_type=text";
        }
        if (argBody.is_number()) {
            return "body_type=number";
        }
        if (argBody.is_boolean()) {
            return "body_type=bool";
        }
        if (!argBody.is_object()) {
            return "body_type=other";
        }
        return argBody.contains("error") ? "body_type=object error_present=true" : "body_type=object error_present=false";
    }

    bool Log::open() {
        // SKSE knows the per-user log folder (Documents/My Games/Skyrim Special Edition/SKSE).
        const auto logDirectory = SKSE::log::log_directory();
        if (!logDirectory) {
            return false;
        }

        // The previous session is kept beside the new one: chim.log.1 is its newest file and
        // chim.1.log.1 is the part spdlog had already rotated. A failed move leaves that file in place.
        const auto logPath = *logDirectory / LOG_FILE_NAME;
        auto backupPath = logPath.parent_path() / (logPath.stem().string() + ".1" + logPath.extension().string());
        std::error_code archiveError;
        const bool keptBackup = archiveFile(backupPath, archiveError);
        std::error_code activeError;
        const bool keptActive = archiveFile(logPath, activeError);
        if (!archiveError && activeError) {
            archiveError = activeError;
        }
        if (keptActive && !keptBackup && !archiveError) {
            backupPath += PREVIOUS_LOG_SUFFIX;
            std::filesystem::remove(backupPath, archiveError);
        }

        try {
            auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(logPath.string(), MAX_ACTIVE_BYTES, MAX_BACKUP_FILES);
            auto logger = std::make_shared<spdlog::logger>("chim", std::move(sink));
            // Flush every line, so the log is complete even if the game crashes right after.
            logger->flush_on(spdlog::level::info);
            logger->set_pattern("[%Y-%m-%dT%H:%M:%S.%eZ] [%l] [%t] %v", spdlog::pattern_time_type::utc);
            spdlog::set_default_logger(std::move(logger));
            spdlog::info("log_opened active_bytes={} backups={} previous_kept={}", MAX_ACTIVE_BYTES, MAX_BACKUP_FILES, (keptActive || keptBackup) ? 1 : 0);
            if (archiveError) {
                spdlog::warn("log_rotate_failed error={}", archiveError.message());
            }
        } catch (const spdlog::spdlog_ex&) {
            return false;
        }
        return true;
    }
}
