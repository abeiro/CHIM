// ActionFiles implementation. The folder is read off the game thread; the server's answer is only logged.

#include "features/actions/ActionFiles.h"

#include "core/LoadEpoch.h"
#include "net/ApiClient.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace chim {
    void ActionFiles::uploadForSession() {
        const auto epoch = LoadEpoch::ready();
        try {
            std::thread([epoch]() {
                // Reads at most MAX_FILES matching files, in name order, and skips any larger than the server accepts.
                // A folder or file the filesystem refuses only logs: nothing may escape this detached thread.
                try {
                    std::error_code error;
                    const std::filesystem::path folder(FOLDER);
                    if (!std::filesystem::is_directory(folder, error)) {
                        return;
                    }
                    // UTF-8 names, so a name outside the system code page neither throws nor reaches the server garbled.
                    const auto nameOf = [](const std::filesystem::path& argPath) {
                        const auto name = argPath.filename().u8string();
                        return std::string(name.begin(), name.end());
                    };
                    std::vector<std::filesystem::path> files;
                    for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
                        const auto name = nameOf(entry.path());
                        std::string lower(name.size(), ' ');
                        std::transform(name.begin(), name.end(), lower.begin(), [](unsigned char argChar) { return static_cast<char>(std::tolower(argChar)); });
                        if (entry.is_regular_file(error) && lower.size() > std::char_traits<char>::length(SUFFIX) && lower.ends_with(SUFFIX)) {
                            files.push_back(entry.path());
                        }
                    }
                    std::sort(files.begin(), files.end());
                    nlohmann::json list = nlohmann::json::array();
                    std::size_t bodyBytes = 0;
                    for (const auto& file : files) {
                        const auto name = nameOf(file);
                        if (list.size() >= MAX_FILES) {
                            spdlog::warn("action_files_skipped reason=too_many limit={}", MAX_FILES);
                            break;
                        }
                        const auto size = std::filesystem::file_size(file, error);
                        if (error || size > MAX_FILE_BYTES) {
                            spdlog::warn("action_file_skipped file={} reason=size", name);
                            error.clear();
                            continue;
                        }
                        std::ifstream stream(file, std::ios::binary);
                        std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
                        if (!stream.good() && !stream.eof()) {
                            spdlog::warn("action_file_skipped file={} reason=read", name);
                            continue;
                        }
                        nlohmann::json row = {{"name", name}, {"csv", std::move(text)}};
                        // The encoded size counts JSON escapes; text that is not UTF-8 cannot be sent at all.
                        std::size_t rowBytes = 0;
                        try {
                            rowBytes = row.dump().size();
                        } catch (const nlohmann::json::exception&) {
                            spdlog::warn("action_file_skipped file={} reason=encoding", name);
                            continue;
                        }
                        if (bodyBytes + rowBytes > MAX_BODY_BYTES) {
                            spdlog::warn("action_file_skipped file={} reason=total_size limit={}", name, MAX_BODY_BYTES);
                            continue;
                        }
                        bodyBytes += rowBytes;
                        list.push_back(std::move(row));
                    }
                    if (list.empty() || !LoadEpoch::isReady(epoch)) {
                        return;
                    }
                    const auto count = list.size();
                    const bool queued = ApiClient::get().post(IMPORT_PATH, {{"files", std::move(list)}}, [](const ApiResponse& argResponse) {
                        if (argResponse.withdrawn) {
                            return;
                        }
                        if (argResponse.status != 200 || !argResponse.body.is_object()) {
                            spdlog::warn("action_files_import_failed status={} error={}", argResponse.status, argResponse.error);
                            return;
                        }
                        for (const auto& file : argResponse.body.value("files", nlohmann::json::array())) {
                            spdlog::info("action_file_import file={} status={}", file.value("name", std::string()), file.value("status", std::string()));
                        }
                    });
                    spdlog::info("action_files_upload files={} queued={}", count, queued);
                } catch (const std::exception& argError) {
                    spdlog::warn("action_files_upload_failed error={}", argError.what());
                }
            }).detach();
        } catch (const std::system_error& argError) {
            spdlog::warn("action_files_upload_not_started error={}", argError.what());
        }
    }
}
