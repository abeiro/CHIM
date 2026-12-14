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
                std::error_code error;
                const std::filesystem::path folder(FOLDER);
                if (!std::filesystem::is_directory(folder, error)) {
                    return;
                }
                std::vector<std::filesystem::path> files;
                for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
                    const auto name = entry.path().filename().string();
                    std::string lower(name.size(), '\0');
                    std::transform(name.begin(), name.end(), lower.begin(), [](unsigned char argChar) { return static_cast<char>(std::tolower(argChar)); });
                    if (entry.is_regular_file(error) && lower.size() > std::char_traits<char>::length(SUFFIX) && lower.ends_with(SUFFIX)) {
                        files.push_back(entry.path());
                    }
                }
                std::sort(files.begin(), files.end());
                nlohmann::json list = nlohmann::json::array();
                for (const auto& file : files) {
                    if (list.size() >= MAX_FILES) {
                        spdlog::warn("action_files_skipped reason=too_many limit={}", MAX_FILES);
                        break;
                    }
                    const auto size = std::filesystem::file_size(file, error);
                    if (error || size > MAX_FILE_BYTES) {
                        spdlog::warn("action_file_skipped file={} reason=size", file.filename().string());
                        error.clear();
                        continue;
                    }
                    std::ifstream stream(file, std::ios::binary);
                    std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
                    if (!stream.good() && !stream.eof()) {
                        spdlog::warn("action_file_skipped file={} reason=read", file.filename().string());
                        continue;
                    }
                    list.push_back({{"name", file.filename().string()}, {"csv", std::move(text)}});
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
            }).detach();
        } catch (const std::system_error& argError) {
            spdlog::warn("action_files_upload_not_started error={}", argError.what());
        }
    }
}
