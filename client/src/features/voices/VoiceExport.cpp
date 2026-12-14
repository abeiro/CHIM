// Voice export. See VoiceExport.h. The previous plugin read every sample at once from a Papyrus
// thread and gave up after 30 seconds; here one sample is read on the game thread at a time and
// the next one only after the server answered, so the game never stalls and the ApiClient queue
// never fills up, however many voice types the load order has.

#include "features/voices/VoiceExport.h"
#include "skyrim/GameTask.h"

#include "core/Text.h"
#include "features/speech/VanillaVoiceMute.h"
#include "features/voices/VoiceSampleList.h"
#include "net/ApiClient.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <system_error>
#include <thread>
#include <utility>

namespace chim {
    namespace {
        // Runs argWork on the game thread. Returns false when SKSE has no task interface.
        bool onGameThread(std::function<void()> argWork) {
            const auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) {
                return false;
            }
            GameTask::add(tasks, std::move(argWork));
            return true;
        }

        // The key a voice type is stored under on the server: its lowercase editor ID, spaces as "_",
        // as the previous plugin sent it and as NPC registration sends voice_id.
        std::string voiceKey(std::string argName) {
            std::transform(argName.begin(), argName.end(), argName.begin(), [](unsigned char argChar) {
                return argChar == ' ' ? '_' : static_cast<char>(std::tolower(argChar));
            });
            return argName;
        }

        // The file's extension in lower case, without the dot: "fuz", "xwm" or "wav" for voice files.
        std::string extensionOf(const std::string& argPath) {
            const auto dot = argPath.find_last_of('.');
            return dot == std::string::npos ? std::string() : voiceKey(argPath.substr(dot + 1));
        }

        // Reads a file through the game's file system, which finds loose files and files inside
        // archives alike. Game thread only. Returns false and the reason when it cannot be read.
        bool readResource(const std::string& argPath, std::string& argBytes, std::string& argFailure) {
            argBytes.clear();
            RE::BSResourceNiBinaryStream resource(argPath);
            if (!resource.good() || !resource.stream) {
                argFailure = "not found";
                return false;
            }
            const auto size = static_cast<std::size_t>(resource.stream->totalSize);
            if (size == 0 || size > VoiceExport::MAX_SAMPLE_BYTES) {
                argFailure = std::format("unusable size ({} bytes)", size);
                return false;
            }
            argBytes.resize(size);
            std::uint64_t bytesRead = 0;
            const auto    error = resource.stream->DoRead(argBytes.data(), size, bytesRead);
            if (error != RE::BSResource::ErrorCode::kNone || bytesRead != size) {
                argFailure = std::format("read failed (error {}, {} of {} bytes)", static_cast<int>(error), bytesRead, size);
                argBytes.clear();
                return false;
            }
            return true;
        }
    }

    VoiceExport& VoiceExport::get() {
        // Heap allocated and never deleted: the folder scan thread may still hold it at process exit.
        static auto* instance = new VoiceExport();
        return *instance;
    }

    void VoiceExport::setProgressHandler(ProgressHandler argHandler) {
        // Set once at kDataLoaded, on the game thread, before any export can start.
        onProgress = std::move(argHandler);
    }

    void VoiceExport::start() {
        // The loaded voice types are listed here, on the game thread; the loose voice folders are
        // searched on a thread of its own, because big voice mods hold thousands of files.
        if (progress.running) {
            report();
            return;
        }
        std::vector<Candidate>       candidates;
        std::vector<VoiceTypeFolder> folders;
        collectVoiceTypes(candidates, folders);
        if (candidates.empty() && folders.empty()) {
            progress = {};
            finish("No voice types are loaded.");
            return;
        }

        ++runId;
        stopRequested = false;
        queue.clear();
        progress = {};
        progress.running = true;
        progress.message = std::format("Looking for samples of {} voice types...", candidates.size() + folders.size());
        report();
        spdlog::info("voice_export_started voice_types={} bundled={}", candidates.size() + folders.size(), candidates.size());

        // The thread only uses its own copies and hands the result back to the game thread. It is
        // detached because nothing waits for it; a stopped export simply ignores its result.
        std::thread([this, id = runId, candidates = std::move(candidates), folders = std::move(folders)]() mutable {
            auto       loose = findLooseSamples(folders);
            const auto missing = folders.size() - loose.size();
            candidates.insert(candidates.end(), std::make_move_iterator(loose.begin()), std::make_move_iterator(loose.end()));
            if (!onGameThread([this, id, candidates = std::move(candidates), missing]() mutable { onCandidatesReady(id, std::move(candidates), missing); })) {
                spdlog::error("voice_export_failed reason=no_task_interface");
            }
        }).detach();
    }

    void VoiceExport::stop() {
        // The sample on its way still arrives; its answer then ends the export.
        if (!progress.running) {
            return;
        }
        stopRequested = true;
        queue.clear();
        progress.message = "Stopping after the current sample...";
        report();
    }

    void VoiceExport::collectVoiceTypes(std::vector<Candidate>& argCandidates, std::vector<VoiceTypeFolder>& argFolders) const {
        // Each voice type is listed once by its key. Voice types with a bundled sample use it, as the
        // previous plugin did; the others are searched for in Data/Sound/Voice/<plugin>/<editor ID>.
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            spdlog::warn("voice_export_no_voice_types reason=no_data_handler");
            return;
        }
        std::map<std::string_view, std::string_view> bundled;
        for (const auto& [key, path] : VoiceSampleList::SAMPLES) {
            bundled.emplace(key, path);
        }
        std::set<std::string> seen;
        for (auto* voiceType : dataHandler->GetFormArray<RE::BGSVoiceType>()) {
            // CHIM's own silent voice type has no audio to export.
            if (!voiceType || VanillaVoiceMute::isSilentVoice(voiceType)) {
                continue;
            }
            const std::string editorId = Text::from(voiceType->GetFormEditorID());
            const auto        key = voiceKey(editorId);
            if (key.empty() || !seen.insert(key).second) {
                continue;
            }
            if (const auto found = bundled.find(key); found != bundled.end()) {
                argCandidates.push_back({key, std::string("Sound\\Voice\\") + std::string(found->second)});
                continue;
            }
            const auto* file = voiceType->GetFile(0);
            if (file && !file->GetFilename().empty()) {
                argFolders.push_back({key, std::string(file->GetFilename()), editorId});
            }
        }
    }

    std::vector<VoiceExport::Candidate> VoiceExport::findLooseSamples(const std::vector<VoiceTypeFolder>& argFolders) {
        // The largest file is taken, as the previous plugin did: it is usually the longest line, and
        // the server keeps only its first seconds. Unreadable folders and files are skipped.
        std::vector<Candidate> found;
        for (const auto& folder : argFolders) {
            try {
                if (auto candidate = findLargestFile(folder)) {
                    found.push_back(std::move(*candidate));
                }
            } catch (const std::exception& argError) {
                // Names the game cannot convert to text (rare characters) end up here.
                spdlog::warn("voice_export_folder_skipped voice={} error={}", folder.voiceId, argError.what());
            }
        }
        return found;
    }

    std::optional<VoiceExport::Candidate> VoiceExport::findLargestFile(const VoiceTypeFolder& argFolder) {
        // Walks Data/Sound/Voice/<plugin>/<editor ID> and keeps the largest voice file within the size limit.
        const auto      root = std::filesystem::path("Data") / "Sound" / "Voice" / argFolder.pluginName / argFolder.editorId;
        std::error_code error;
        if (!std::filesystem::is_directory(root, error)) {
            return std::nullopt;
        }
        std::filesystem::path best;
        std::uintmax_t        bestSize = 0;
        for (auto entry = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, error);
             !error && entry != std::filesystem::recursive_directory_iterator(); entry.increment(error)) {
            const auto extension = extensionOf(entry->path().string());
            if (extension != "fuz" && extension != "xwm" && extension != "wav") {
                continue;
            }
            std::error_code sizeError;
            const auto      size = entry->is_regular_file(sizeError) ? entry->file_size(sizeError) : 0;
            if (!sizeError && size > bestSize && size <= MAX_SAMPLE_BYTES) {
                best = entry->path();
                bestSize = size;
            }
        }
        if (bestSize == 0) {
            return std::nullopt;
        }
        // The game's file system names it from Data/ on, with backslashes.
        auto resourcePath = best.lexically_relative("Data").string();
        std::replace(resourcePath.begin(), resourcePath.end(), '/', '\\');
        return Candidate{argFolder.voiceId, resourcePath};
    }

    void VoiceExport::onCandidatesReady(std::uint64_t argRunId, std::vector<Candidate> argCandidates, std::size_t argMissing) {
        // A result that arrives after the export was stopped (or restarted) is dropped.
        if (argRunId != runId || !progress.running) {
            return;
        }
        progress.total = argCandidates.size();
        progress.missing = argMissing;
        spdlog::info("voice_export_samples_found samples={} missing={}", progress.total, progress.missing);
        if (stopRequested) {
            finish("Stopped.");
            return;
        }
        queue.assign(std::make_move_iterator(argCandidates.begin()), std::make_move_iterator(argCandidates.end()));
        sendNext();
    }

    void VoiceExport::sendNext() {
        // Samples that cannot be read are counted as failed and the next one is tried at once.
        while (!queue.empty()) {
            auto candidate = std::move(queue.front());
            queue.pop_front();

            std::string bytes;
            std::string failure;
            if (!readResource(candidate.resourcePath, bytes, failure)) {
                ++progress.failed;
                spdlog::warn("voice_export_read_failed voice={} path={} reason={}", candidate.voiceId, candidate.resourcePath, failure);
                continue;
            }

            progress.message = std::format("Sending {} ({} of {})...", candidate.voiceId, progress.stored + progress.failed + 1, progress.total);
            report();
            nlohmann::json body{{"type", "tts.voice_sample"},
                {"voice_id", candidate.voiceId},
                {"format", extensionOf(candidate.resourcePath)},
                {"source_path", candidate.resourcePath},
                {"audio", Text::base64(bytes)}};
            const auto queued = ApiClient::get().post(UPLOAD_PATH, std::move(body), [id = runId, voiceId = candidate.voiceId](const ApiResponse& argResponse) {
                // Worker thread: only plain values go back to the game thread.
                auto error = argResponse.body.is_object() ? argResponse.body.value("error", std::string()) : std::string();
                if (error.empty()) {
                    error = argResponse.error;
                }
                onGameThread([id, voiceId, status = argResponse.status, connected = argResponse.connected, error = std::move(error)]() {
                    VoiceExport::get().onUploaded(id, voiceId, status, connected, error);
                });
            });
            if (!queued) {
                finish("The server connection is not available; check ApiUrl in chim.ini.");
            }
            return;
        }
        finish(stopRequested ? "Stopped." : "Done.");
    }

    void VoiceExport::onUploaded(std::uint64_t argRunId, const std::string& argVoiceId, int argStatus, bool argConnected, const std::string& argError) {
        // A server that cannot be reached ends the export: every other sample would fail the same way.
        if (argRunId != runId || !progress.running) {
            return;
        }
        if (argStatus == 200) {
            ++progress.stored;
        } else {
            ++progress.failed;
            spdlog::warn("voice_export_upload_failed voice={} status={} error={}", argVoiceId, argStatus, argError);
        }
        if (!argConnected) {
            finish("The server could not be reached.");
            return;
        }
        if (stopRequested) {
            finish("Stopped.");
            return;
        }
        sendNext();
    }

    void VoiceExport::finish(const std::string& argMessage) {
        // The summary goes to the window, the log and, since the window may be closed, a notification.
        progress.running = false;
        queue.clear();
        progress.message = std::format("{} {} stored, {} failed, {} without a sample.", argMessage, progress.stored, progress.failed, progress.missing);
        report();
        spdlog::info("voice_export_finished stored={} failed={} missing={} message={}", progress.stored, progress.failed, progress.missing, argMessage);
        RE::SendHUDMessage::ShowHUDMessage(("CHIM voices: " + progress.message).c_str(), nullptr, false);
    }

    void VoiceExport::report() {
        // Game thread, so the handler may call into the Utilities window directly.
        if (onProgress) {
            onProgress(progress);
        }
    }
}
