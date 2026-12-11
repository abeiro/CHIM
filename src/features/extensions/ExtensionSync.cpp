// ExtensionSync implementation. One worker thread does the scan, the sync request wait, the uploads and the
// installs in order, so there is never more than one upload running. The sync request itself goes through the
// ordered queue (after the plugin manifest); uploads and installs use their own connections.

#include "features/extensions/ExtensionSync.h"

#include "core/LoadEpoch.h"
#include "features/connection/ServerHandshake.h"
#include "features/extensions/ExtensionApi.h"
#include "skyrim/GameTask.h"

#include <spdlog/spdlog.h>

#include <Windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <utility>

namespace chim {
    namespace {
        constexpr auto SYNC_PATH = "/api/v1/extensions/sync";
        constexpr auto UPLOAD_PATH = "/api/v1/extensions/upload/";
        constexpr std::array<std::chrono::seconds, 3> RETRY_DELAYS = {std::chrono::seconds(1), std::chrono::seconds(2), std::chrono::seconds(4)};
        // A 409 or a 200 that does not move the offset forward this often in a row stops the file.
        constexpr int MAX_STALLED_ANSWERS = 3;
        // The oldest SKSE build whose load interface answers GetPluginInfo (packed as SKSE reports it).
        constexpr std::uint32_t SKSE_PLUGIN_INFO_VERSION = 0x02010000;

        // Percent-encodes a query value; letters, digits, - _ . ~ and / are kept.
        std::string encodeQuery(const std::string& argText) {
            constexpr std::string_view HEX = "0123456789ABCDEF";
            std::string encoded;
            for (const auto character : argText) {
                const auto code = static_cast<unsigned char>(character);
                if ((code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9') || code == '-' || code == '_' ||
                    code == '.' || code == '~' || code == '/') {
                    encoded.push_back(character);
                } else {
                    encoded.push_back('%');
                    encoded.push_back(HEX[code >> 4]);
                    encoded.push_back(HEX[code & 0xF]);
                }
            }
            return encoded;
        }

        // A status object the game writes itself, in the server's shape.
        nlohmann::json gameStatus(const std::string& argState, int argCode, const std::string& argVersion, const char* argReason) {
            return {{"state", argState}, {"code", argCode}, {"version", argVersion}, {"source", "mod"},
                {"reason", argReason ? nlohmann::json(argReason) : nlohmann::json(nullptr)}, {"message", ""}};
        }

        // The error code and received count of an answer, for logs.
        std::string describe(const ApiResponse& argResponse) {
            std::string code = argResponse.error;
            if (argResponse.body.is_object() && argResponse.body.contains("error") && argResponse.body["error"].is_string()) {
                code = argResponse.body["error"].get<std::string>();
            }
            return std::format("status={} error={}", argResponse.status, code.empty() ? "none" : code);
        }

        // The server's received count, or nothing when the answer has none.
        std::optional<std::uint64_t> receivedOf(const ApiResponse& argResponse) {
            if (argResponse.body.is_object() && argResponse.body.contains("received") && argResponse.body["received"].is_number_unsigned()) {
                return argResponse.body["received"].get<std::uint64_t>();
            }
            return std::nullopt;
        }

        // True when argVersion (major.minor.patch, anything after the patch ignored) is at least the extension
        // API that saves game problems. "unknown" or any other text is false.
        bool savesProblems(const std::string& argVersion) {
            std::array<int, 3> parts{};
            const char* cursor = argVersion.data();
            const char* end = cursor + argVersion.size();
            for (std::size_t index = 0; index < parts.size(); ++index) {
                const auto [next, error] = std::from_chars(cursor, end, parts[index]);
                if (error != std::errc()) {
                    return false;
                }
                cursor = next;
                if (index + 1 < parts.size()) {
                    if (cursor == end || *cursor != '.') {
                        return false;
                    }
                    ++cursor;
                }
            }
            const std::array<int, 3> minimum = {ExtensionSync::PROBLEMS_API_MAJOR, ExtensionSync::PROBLEMS_API_MINOR, ExtensionSync::PROBLEMS_API_PATCH};
            return parts >= minimum;
        }

        // One plain HUD line for one extension: what happened and what the player can do, named by argName. ""
        // when nothing needs saying (running as before, waiting, or switched off by the user).
        std::string noticeLine(const std::string& argName, const nlohmann::json& argEntry, const std::vector<std::string>& argMissing,
            bool argInstalledNow, const std::string& argPreviousVersion) {
            const auto state = argEntry.value("state", std::string());
            const auto reason = argEntry.contains("reason") && argEntry["reason"].is_string() ? argEntry["reason"].get<std::string>() : std::string();
            const auto version = argEntry.contains("version") && argEntry["version"].is_string() ? argEntry["version"].get<std::string>() : std::string();
            constexpr auto SEE_PAGE = " - see Settings > Server Plugins";
            if (argInstalledNow && (state == "enabled" || state == "user_disabled")) {
                if (!argPreviousVersion.empty() && argPreviousVersion != version) {
                    return std::format("{} updated to {}", argName, version);
                }
                return std::format("{} {} installed", argName, version);
            }
            if (state == "missing_plugin") {
                if (argMissing.empty()) {
                    return std::format("{} needs a game plugin that is not loaded{}", argName, SEE_PAGE);
                }
                // At most three names keep the line short; Server Plugins lists them all.
                std::string names;
                for (std::size_t index = 0; index < argMissing.size() && index < 3; ++index) {
                    names += (index == 0 ? "" : ", ") + argMissing[index];
                }
                if (argMissing.size() > 3) {
                    names += std::format(" and {} more", argMissing.size() - 3);
                }
                return std::format("{} needs {}", argName, names);
            }
            if (state == "incompatible") {
                if (reason == "server_too_old" || reason == "needs_newer_server_api") {
                    return std::format("{} needs a newer CHIM server - update DwemerDistro", argName);
                }
                if (reason == "cannot_downgrade") {
                    return std::format("{}: newer version already installed - reinstall the newer mod", argName);
                }
                if (reason == "missing_extension") {
                    return std::format("{} needs another CHIM plugin first{}", argName, SEE_PAGE);
                }
                if (reason == "conflict") {
                    return std::format("{} conflicts with another CHIM plugin{}", argName, SEE_PAGE);
                }
                return std::format("{} cannot run on this server{}", argName, SEE_PAGE);
            }
            if (state == "failed") {
                if (reason == "auto_disabled") {
                    return std::format("{} was switched off after repeated errors{}", argName, SEE_PAGE);
                }
                return std::format("{} could not be installed{}", argName, SEE_PAGE);
            }
            return {};
        }
    }

    ExtensionSync& ExtensionSync::get() {
        // Heap allocated and never deleted, so no destructor joins the worker at process exit.
        static auto* instance = new ExtensionSync();
        return *instance;
    }

    void ExtensionSync::install(const SKSE::LoadInterface* argSkse) {
        // The load interface stays valid for the whole process; it is only read later.
        skse = argSkse;
    }

    void ExtensionSync::startScan() {
        // Game plugin names come from the data handler, so they are read here on the game thread. Everything else
        // (manifests, file reads, hashes) runs on the worker.
        {
            std::lock_guard lock(mutex);
            if (started) {
                return;
            }
            started = true;
        }
        ExtensionScanInput input;
        input.root = std::filesystem::path(EXTENSIONS_FOLDER);
        if (const auto logDirectory = SKSE::log::log_directory()) {
            input.cacheFile = *logDirectory / HASH_CACHE_FILE;
        }
        if (const auto* dataHandler = RE::TESDataHandler::GetSingleton()) {
            const auto addName = [&input](const RE::TESFile* argFile) {
                if (argFile) {
                    std::string name(argFile->GetFilename());
                    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char argChar) {
                        return static_cast<char>(argChar >= 'A' && argChar <= 'Z' ? argChar - 'A' + 'a' : argChar);
                    });
                    input.loadedPlugins.push_back(std::move(name));
                }
            };
            const auto* const* mods = dataHandler->GetLoadedMods();
            for (std::uint32_t index = 0; mods && index < dataHandler->GetLoadedModCount(); ++index) {
                addName(mods[index]);
            }
            const auto* const* lightMods = dataHandler->GetLoadedLightMods();
            for (std::uint32_t index = 0; lightMods && index < dataHandler->GetLoadedLightModCount(); ++index) {
                addName(lightMods[index]);
            }
        } else {
            spdlog::warn("extension_scan_plugins_unknown reason=no_data_handler");
        }
        // SKSE answers plugin names on AE and newer SE builds. Older builds and VR fall back to a loaded DLL of that name.
        const bool pluginInfo = skse && !REL::Module::IsVR() && skse->SKSEVersion() >= SKSE_PLUGIN_INFO_VERSION;
        spdlog::info("extension_scan_started plugins={} skse_check={}", input.loadedPlugins.size(), pluginInfo ? "plugin_info" : "module_name");
        input.isSksePluginLoaded = [loadInterface = skse, pluginInfo](const std::string& argName) {
            if (pluginInfo) {
                return loadInterface->GetPluginInfo(argName.c_str()) != nullptr;
            }
            return GetModuleHandleA((argName + ".dll").c_str()) != nullptr;
        };
        worker = std::thread(&ExtensionSync::run, this, std::move(input));
    }

    void ExtensionSync::onHandshake(std::uint64_t argGeneration, ServerSupport argSupport) {
        // A second answer for the same connection that says the same thing changes nothing, so a health check from
        // the chat does not start the sync again.
        {
            std::lock_guard lock(mutex);
            if (argGeneration == requestedGeneration && argSupport == requestedSupport) {
                return;
            }
            runningStop.request_stop();
            runningStop = std::stop_source();
            requestedGeneration = argGeneration;
            requestedSupport = argSupport;
        }
        wakeUp.notify_all();
    }

    void ExtensionSync::onConnectionLost() {
        // The running sync stops at its next check; the next health answer starts a new one.
        std::lock_guard lock(mutex);
        runningStop.request_stop();
    }

    void ExtensionSync::onLoadingFinished() {
        // From the first loading screen on, HUD lines are shown at once.
        std::vector<std::string> lines;
        {
            std::lock_guard lock(mutex);
            hudReady = true;
            lines.swap(pendingLines);
        }
        if (!lines.empty()) {
            showLines(std::move(lines));
        }
    }

    int ExtensionSync::statusCode(const std::string& argId) const {
        // Unknown ids are code 0, as in the state table.
        std::lock_guard lock(mutex);
        const auto found = statusCache.find(argId);
        if (found == statusCache.end() || !found->second.contains("code") || !found->second["code"].is_number_integer()) {
            return 0;
        }
        return found->second["code"].get<int>();
    }

    std::string ExtensionSync::version(const std::string& argId) const {
        std::lock_guard lock(mutex);
        const auto found = statusCache.find(argId);
        if (found == statusCache.end() || !found->second.contains("version") || !found->second["version"].is_string()) {
            return {};
        }
        return found->second["version"].get<std::string>();
    }

    std::optional<nlohmann::json> ExtensionSync::setting(const std::string& argId, const std::string& argKey) const {
        std::lock_guard lock(mutex);
        const auto found = settingsCache.find(argId);
        if (found == settingsCache.end() || !found->second.contains(argKey)) {
            return std::nullopt;
        }
        return found->second[argKey];
    }

    void ExtensionSync::onStatusPush(const nlohmann::json& argData) {
        // Only failed entries are worth a HUD line: the player did the rest on Server Plugins.
        const auto status = argData.value("status", nlohmann::json());
        if (!status.is_object()) {
            spdlog::warn("extension_status_push_ignored reason=no_status");
            return;
        }
        std::vector<std::string> lines;
        {
            std::lock_guard lock(mutex);
            for (const auto& [id, entry] : status.items()) {
                if (!entry.is_object()) {
                    continue;
                }
                const auto state = entry.value("state", std::string("unknown"));
                const auto previous = statusCache.find(id);
                const bool wasFailed = previous != statusCache.end() && previous->second.value("state", std::string()) == "failed";
                if (state == "failed" && !wasFailed) {
                    // A bundled or manual extension has no scanned folder, so its id names it.
                    const auto scanned = std::find_if(extensions.begin(), extensions.end(), [&id](const ScannedExtension& argExtension) {
                        return argExtension.id == id;
                    });
                    const auto name = scanned == extensions.end() || scanned->name.empty() ? id : scanned->name;
                    const auto line = takeNotice(id, noticeLine(name, entry, {}, false, {}));
                    if (!line.empty()) {
                        lines.push_back(line);
                    }
                }
                statusCache[id] = entry;
                spdlog::info("extension_status_pushed id={} state={}", id, state);
            }
        }
        if (argData.contains("settings") && argData["settings"].is_object()) {
            mergeSettings(argData["settings"]);
        }
        if (!lines.empty()) {
            showLines(std::move(lines));
        }
        announceReady();
    }

    void ExtensionSync::mergeSettings(const nlohmann::json& argSettings) {
        // Each listed extension's settings are replaced whole; others keep theirs.
        std::lock_guard lock(mutex);
        for (const auto& [id, values] : argSettings.items()) {
            if (values.is_object()) {
                settingsCache[id] = values;
            }
        }
    }

    void ExtensionSync::announceReady() {
        // Every source counts, so a plugin waiting for a bundled or manual extension hears about it too.
        std::size_t enabled = 0;
        {
            std::lock_guard lock(mutex);
            enabled = static_cast<std::size_t>(std::count_if(statusCache.begin(), statusCache.end(), [](const auto& argEntry) {
                return argEntry.second.value("state", std::string()) == "enabled";
            }));
        }
        ExtensionApi::sendModEvent(ExtensionApi::EXTENSIONS_READY_EVENT, "", static_cast<float>(enabled));
    }

    void ExtensionSync::run(ExtensionScanInput argInput) {
        // 1. The scan, once per game session. A sync asked for meanwhile waits for it.
        auto scanned = ExtensionScan::run(argInput);
        {
            std::lock_guard lock(mutex);
            extensions = std::move(scanned);
        }

        // 2. One sync per new handshake generation. A newer generation stops the running one first (onHandshake).
        while (true) {
            std::uint64_t   generation = 0;
            ServerSupport   support = ServerSupport::Unknown;
            std::stop_token stop;
            {
                std::unique_lock lock(mutex);
                wakeUp.wait(lock, [this]() { return requestedGeneration != handledGeneration; });
                generation = requestedGeneration;
                support = requestedSupport;
                handledGeneration = generation;
                stop = runningStop.get_token();
            }
            try {
                if (support == ServerSupport::Available) {
                    runSync(generation, stop);
                } else if (support == ServerSupport::Missing) {
                    // No sync without the capability: every scanned extension waits for a newer server.
                    spdlog::info("extension_sync_skipped reason=server_too_old");
                    auto status = nlohmann::json::object();
                    for (const auto& extension : extensions) {
                        status[extension.id] = gameStatus("incompatible", STATUS_INCOMPATIBLE, extension.version, "server_too_old");
                    }
                    report(status, false);
                }
            } catch (const std::exception& argError) {
                spdlog::error("extension_sync_failed reason=exception error=\"{}\"", argError.what());
            }
        }
    }

    void ExtensionSync::runSync(std::uint64_t argGeneration, std::stop_token argStop) {
        // Request, then each needed extension in the server's order, then one report.
        spdlog::info("extension_sync_started generation={} extensions={}", argGeneration, extensions.size());
        const auto response = sendSyncRequest(argGeneration, argStop);
        if (!response || response->withdrawn) {
            spdlog::info("extension_sync_dropped reason=reconnected generation={}", argGeneration);
            return;
        }
        const auto& body = response->body;
        if (response->status != 200 || !body.is_object() || body.value("type", "") != "extensions.synced" || !body.contains("status") ||
            !body["status"].is_object()) {
            spdlog::warn("extension_sync_failed {}", describe(*response));
            auto status = nlohmann::json::object();
            for (const auto& extension : extensions) {
                status[extension.id] = gameStatus("pending", STATUS_PENDING, extension.version, nullptr);
            }
            report(status, true);
            return;
        }

        auto status = body["status"];
        if (body.contains("settings") && body["settings"].is_object()) {
            mergeSettings(body["settings"]);
        }
        // Servers before extension API 1.8 send no removed list; what was sent stays remembered then.
        if (body.contains("removed") && body["removed"].is_array()) {
            noteRemoved(body["removed"]);
        }
        const auto need = body.contains("need") && body["need"].is_array() ? body["need"] : nlohmann::json::array();
        const auto extensionApi = body.contains("extension_api") && body["extension_api"].is_string() ? body["extension_api"].get<std::string>() : "unknown";
        spdlog::info("extension_sync_answered need={} status={} extension_api={}", need.size(), status.size(), extensionApi);
        std::set<std::string> installed;
        std::vector<std::pair<const ScannedExtension*, std::string>> uploadFailures;
        for (const auto& id : need) {
            if (!id.is_string()) {
                continue;
            }
            const auto found = std::find_if(extensions.begin(), extensions.end(), [&id](const ScannedExtension& argExtension) {
                return argExtension.id == id.get_ref<const std::string&>();
            });
            if (found == extensions.end() || found->error) {
                spdlog::warn("extension_upload_skipped id={} reason={}", id.get<std::string>(), found == extensions.end() ? "not_scanned" : "has_error");
                continue;
            }
            spdlog::info("extension_upload_started id={} version={} folder_hash={} files={} size={}", found->id, found->version, found->folderHash,
                found->files.size(), found->size);
            auto outcome = uploadExtension(*found, argGeneration, argStop);
            if (outcome.cancelled) {
                spdlog::info("extension_sync_cancelled id={} generation={}", found->id, argGeneration);
                return;
            }
            if (!outcome.failure.empty()) {
                spdlog::warn("extension_upload_failed id={} detail=\"{}\"", found->id, outcome.failure);
                status[found->id] = gameStatus("failed", STATUS_FAILED, found->version, "upload_failed");
                uploadFailures.emplace_back(&*found, outcome.failure);
                continue;
            }
            spdlog::info("extension_installed id={} state={} reason={}", found->id, outcome.status.value("state", "unknown"),
                outcome.status.contains("reason") && outcome.status["reason"].is_string() ? outcome.status["reason"].get<std::string>() : "none");
            status[found->id] = std::move(outcome.status);
            installed.insert(found->id);
        }

        // Problems found in the sync request are saved by the server; only failed uploads are sent here, after
        // every upload, and only to a server that saves them. A sync that does not list an id forgets its problem.
        if (!uploadFailures.empty() && !savesProblems(extensionApi)) {
            spdlog::info("extension_problems_not_sent count={} reason=server_too_old extension_api={}", uploadFailures.size(), extensionApi);
        } else {
            for (const auto& [extension, detail] : uploadFailures) {
                if (!isCurrent(argGeneration, argStop)) {
                    spdlog::info("extension_sync_cancelled id={} generation={} stage=problem", extension->id, argGeneration);
                    return;
                }
                sendProblem(*extension, detail, argStop);
            }
        }
        report(status, false, installed);
        sendRemovedEvents();
    }

    void ExtensionSync::noteRemoved(const nlohmann::json& argRemoved) {
        // Entries without a string id and since are skipped; the list is bounded like everything the server sends.
        std::vector<std::pair<std::string, std::string>> listed;
        for (const auto& entry : argRemoved) {
            if (listed.size() >= MAX_REMOVED) {
                break;
            }
            if (!entry.is_object() || !entry.contains("id") || !entry["id"].is_string() || !entry.contains("since") || !entry["since"].is_string()) {
                continue;
            }
            const auto& id = entry["id"].get_ref<const std::string&>();
            const auto& since = entry["since"].get_ref<const std::string&>();
            if (!id.empty() && id.size() <= 64 && !since.empty() && since.size() <= 64) {
                listed.emplace_back(id, since);
            }
        }
        std::lock_guard lock(mutex);
        loadRemovedSent();
        const auto before = removedSent.size();
        std::erase_if(removedSent, [&listed](const auto& argSent) { return std::find(listed.begin(), listed.end(), argSent) == listed.end(); });
        if (removedSent.size() != before) {
            saveRemovedSent();
        }
        removedListed = std::move(listed);
        spdlog::info("extension_removed_listed count={} already_sent={}", removedListed.size(), removedSent.size());
    }

    void ExtensionSync::sendRemovedEvents() {
        // Scripts listen only in a loaded game, so a removal waits for one; it is remembered before the event leaves.
        if (!LoadEpoch::isReady(LoadEpoch::ready())) {
            return;
        }
        std::vector<std::string> ids;
        {
            std::lock_guard lock(mutex);
            if (removedListed.empty()) {
                return;
            }
            loadRemovedSent();
            for (const auto& removal : removedListed) {
                if (removedSent.insert(removal).second) {
                    ids.push_back(removal.first);
                }
            }
            if (!ids.empty()) {
                saveRemovedSent();
            }
        }
        for (const auto& id : ids) {
            spdlog::info("extension_removed_announced id={}", id);
            ExtensionApi::sendModEvent(ExtensionApi::EXTENSION_REMOVED_EVENT, id, 0.0f);
        }
    }

    void ExtensionSync::loadRemovedSent() {
        // A missing or unreadable file means nothing was sent yet.
        if (removedLoaded) {
            return;
        }
        removedLoaded = true;
        std::ifstream file(REMOVED_SENT_FILE, std::ios::binary);
        if (!file) {
            return;
        }
        const auto saved = nlohmann::json::parse(file, nullptr, false);
        if (saved.is_discarded() || !saved.is_object() || !saved.contains("sent") || !saved["sent"].is_array()) {
            spdlog::warn("extension_removed_file_ignored path={} reason=malformed", REMOVED_SENT_FILE);
            return;
        }
        for (const auto& entry : saved["sent"]) {
            if (removedSent.size() >= MAX_REMOVED) {
                break;
            }
            if (entry.is_object() && entry.value("id", nlohmann::json()).is_string() && entry.value("since", nlohmann::json()).is_string()) {
                removedSent.emplace(entry["id"].get<std::string>(), entry["since"].get<std::string>());
            }
        }
    }

    void ExtensionSync::saveRemovedSent() const {
        // A small file rewritten whole; a failed write only means a removal may be announced once more.
        auto sent = nlohmann::json::array();
        for (const auto& [id, since] : removedSent) {
            sent.push_back({{"id", id}, {"since", since}});
        }
        std::ofstream file(REMOVED_SENT_FILE, std::ios::binary | std::ios::trunc);
        if (!file || !(file << nlohmann::json{{"sent", std::move(sent)}}.dump())) {
            spdlog::warn("extension_removed_file_not_written path={}", REMOVED_SENT_FILE);
        }
    }

    std::optional<ApiResponse> ExtensionSync::sendSyncRequest(std::uint64_t argGeneration, std::stop_token argStop) {
        // The answer arrives on the API worker; this worker waits for it in short steps so a reconnect stops the wait.
        auto entries = nlohmann::json::array();
        for (const auto& extension : extensions) {
            entries.push_back(ExtensionScan::syncEntry(extension));
        }
        const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
        nlohmann::json body = {
            {"type", "extensions.sync"},
            {"sync", SYNC_PROTOCOL},
            {"dll", plugin ? plugin->GetVersion().string(".") : std::string()},
            // The mod manager profile is not known to the plugin; the field is display only.
            {"profile_name", ""},
            {"extensions", std::move(entries)},
        };

        struct Answer {
            std::mutex                 mutex;
            std::condition_variable    ready;
            std::optional<ApiResponse> response;
        };
        auto answer = std::make_shared<Answer>();
        const bool queued = ApiClient::get().post(SYNC_PATH, std::move(body), [answer](const ApiResponse& argResponse) {
            {
                std::lock_guard lock(answer->mutex);
                answer->response = argResponse;
            }
            answer->ready.notify_all();
        });
        if (!queued) {
            ApiResponse refused;
            refused.error = "not_queued";
            return refused;
        }
        std::unique_lock lock(answer->mutex);
        while (!answer->response) {
            if (!isCurrent(argGeneration, argStop)) {
                return std::nullopt;
            }
            answer->ready.wait_for(lock, std::chrono::milliseconds(250));
        }
        // An answer that arrives after a reconnect describes the old connection and is dropped.
        if (!isCurrent(argGeneration, argStop)) {
            return std::nullopt;
        }
        return answer->response;
    }

    ExtensionSync::UploadOutcome ExtensionSync::uploadExtension(const ScannedExtension& argExtension, std::uint64_t argGeneration, std::stop_token argStop) {
        // 5.1 the generated list, 5.2 the files the server still needs, 5.3 install.
        UploadOutcome outcome;
        const auto basePath = std::string(UPLOAD_PATH) + argExtension.id + "/" + argExtension.folderHash;
        const auto listingPath = basePath + "?path=" + encodeQuery(ExtensionScan::LISTING_NAME) + "&offset=0";
        const auto listing = sendWithRetry([&]() { return ApiClient::get().putExtensionChunk(listingPath, argExtension.listing, argStop); }, argGeneration, argStop);
        if (listing.error == "cancelled") {
            outcome.cancelled = true;
            return outcome;
        }
        if (listing.status != 200 || !listing.body.is_object() || !listing.body.contains("need_files") || !listing.body["need_files"].is_array()) {
            outcome.failure = "listing " + describe(listing);
            return outcome;
        }
        const auto& needFiles = listing.body["need_files"];
        spdlog::info("extension_upload_listing id={} need_files={} of={}", argExtension.id, needFiles.size(), argExtension.files.size());

        for (const auto& needed : needFiles) {
            const auto file = needed.is_string() ? std::find_if(argExtension.files.begin(), argExtension.files.end(),
                                                       [&needed](const ExtensionFile& argFile) { return argFile.path == needed.get_ref<const std::string&>(); })
                                                 : argExtension.files.end();
            if (file == argExtension.files.end()) {
                outcome.failure = "unknown_file " + needed.dump();
                return outcome;
            }
            const auto result = uploadFile(basePath, *file, argGeneration, argStop);
            if (result == "cancelled") {
                outcome.cancelled = true;
                return outcome;
            }
            if (!result.empty()) {
                outcome.failure = file->path + " " + result;
                return outcome;
            }
        }

        const auto install = sendWithRetry([&]() { return ApiClient::get().postExtensionInstall(basePath + "/install", argStop); }, argGeneration, argStop);
        if (install.error == "cancelled") {
            outcome.cancelled = true;
            return outcome;
        }
        if (install.status != 200 || !install.body.is_object() || !install.body.contains("status") || !install.body["status"].is_object()) {
            outcome.failure = "install " + describe(install);
            return outcome;
        }
        outcome.status = install.body["status"];
        return outcome;
    }

    std::string ExtensionSync::uploadFile(const std::string& argBasePath, const ExtensionFile& argFile, std::uint64_t argGeneration, std::stop_token argStop) {
        // The offset follows the server's received count, so a resumed upload never sends bytes twice. An empty
        // file is one request with an empty body.
        std::ifstream stream(argFile.fullPath, std::ios::binary);
        if (!stream) {
            return "unreadable";
        }
        std::uint64_t offset = 0;
        bool          resent = false;
        int           stalled = 0;
        std::string   chunk;
        while (true) {
            if (offset > argFile.size) {
                return std::format("received_beyond_size received={}", offset);
            }
            chunk.resize(static_cast<std::size_t>(std::min<std::uint64_t>(CHUNK_BYTES, argFile.size - offset)));
            stream.clear();
            stream.seekg(static_cast<std::streamoff>(offset));
            stream.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
            if (static_cast<std::size_t>(stream.gcount()) != chunk.size()) {
                return "changed_on_disk";
            }
            const auto path = argBasePath + "?path=" + encodeQuery(argFile.path) + "&offset=" + std::to_string(offset);
            const auto answer = sendWithRetry([&]() { return ApiClient::get().putExtensionChunk(path, chunk, argStop); }, argGeneration, argStop);
            if (answer.error == "cancelled") {
                return "cancelled";
            }
            const auto received = receivedOf(answer);
            if (answer.status == 200 && answer.body.is_object()) {
                if (answer.body.value("complete", false)) {
                    spdlog::debug("extension_file_uploaded path={} size={}", argFile.path, argFile.size);
                    return {};
                }
                if (!received || *received <= offset) {
                    if (++stalled >= MAX_STALLED_ANSWERS) {
                        return "no_progress " + describe(answer);
                    }
                } else {
                    stalled = 0;
                }
                offset = received.value_or(offset);
                continue;
            }
            if (answer.status == 409 && received) {
                // offset_mismatch: resume from what the server already holds.
                spdlog::info("extension_upload_resumed path={} offset={} received={}", argFile.path, offset, *received);
                if (++stalled >= MAX_STALLED_ANSWERS) {
                    return "no_progress " + describe(answer);
                }
                offset = *received;
                continue;
            }
            if (answer.status == 422 && !resent) {
                // hash_mismatch: the server dropped the file; it is sent once more from the start.
                spdlog::warn("extension_upload_resent path={} reason=hash_mismatch", argFile.path);
                resent = true;
                offset = 0;
                continue;
            }
            return describe(answer);
        }
    }

    ApiResponse ExtensionSync::sendWithRetry(const std::function<ApiResponse()>& argSend, std::uint64_t argGeneration, std::stop_token argStop) {
        // 5xx and no answer are retried after 1, 2 and 4 seconds; every other answer is returned at once.
        ApiResponse cancelled;
        cancelled.error = "cancelled";
        for (std::size_t attempt = 0;; ++attempt) {
            if (!isCurrent(argGeneration, argStop)) {
                return cancelled;
            }
            auto answer = argSend();
            if (answer.error == "cancelled" || (answer.status != 0 && answer.status < 500) || attempt >= RETRY_DELAYS.size()) {
                return answer;
            }
            spdlog::info("extension_upload_retry attempt={} delay={}s {}", attempt + 1, RETRY_DELAYS[attempt].count(), describe(answer));
            const auto until = std::chrono::steady_clock::now() + RETRY_DELAYS[attempt];
            while (std::chrono::steady_clock::now() < until) {
                if (!isCurrent(argGeneration, argStop)) {
                    return cancelled;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    }

    bool ExtensionSync::isCurrent(std::uint64_t argGeneration, std::stop_token argStop) const {
        // A stop request, a reconnect or an API failure all end the running sync.
        return !argStop.stop_requested() && ServerHandshake::get().extensionSyncGeneration() == argGeneration;
    }

    void ExtensionSync::sendProblem(const ScannedExtension& argExtension, const std::string& argDetail, std::stop_token argStop) {
        // One attempt, no retry: a lost report only means Server Plugins shows the problem after the next failed sync.
        const nlohmann::json body = {
            {"type", "extensions.problem"},
            {"sync", SYNC_PROTOCOL},
            {"id", argExtension.id},
            {"version", argExtension.version},
            {"folder_hash", argExtension.folderHash},
            {"reason", "upload_failed"},
            {"message", "The game could not upload this plugin to the server (" + argDetail + "). Restart Skyrim to try again."},
        };
        // The detail may hold a file path; invalid UTF-8 is replaced instead of throwing.
        const auto answer = ApiClient::get().postExtensionProblem(body.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace), argStop);
        if (answer.status == 200 && answer.body.is_object() && answer.body.value("type", "") == "extensions.problem_saved") {
            spdlog::info("extension_problem_saved id={} reason=upload_failed", argExtension.id);
        } else {
            spdlog::warn("extension_problem_not_saved id={} {}", argExtension.id, describe(answer));
        }
    }

    std::string ExtensionSync::takeNotice(const std::string& argId, const std::string& argLine) {
        // The same line for the same plugin is shown once per game session; a different outcome is shown again.
        if (argLine.empty()) {
            return {};
        }
        auto& shown = shownNotices[argId];
        if (shown == argLine) {
            return {};
        }
        shown = argLine;
        return argLine;
    }

    void ExtensionSync::loadInstalledVersions() {
        // A missing or unreadable file means no version was seen yet, so the next install says "installed".
        if (installedLoaded) {
            return;
        }
        installedLoaded = true;
        std::ifstream file(INSTALLED_VERSIONS_FILE, std::ios::binary);
        if (!file) {
            return;
        }
        const auto saved = nlohmann::json::parse(file, nullptr, false);
        if (saved.is_discarded() || !saved.is_object() || !saved.contains("versions") || !saved["versions"].is_object()) {
            spdlog::warn("extension_versions_file_ignored path={} reason=malformed", INSTALLED_VERSIONS_FILE);
            return;
        }
        for (const auto& [id, version] : saved["versions"].items()) {
            if (installedVersions.size() >= ExtensionScan::MAX_EXTENSIONS) {
                break;
            }
            if (version.is_string()) {
                installedVersions[id] = version.get<std::string>();
            }
        }
    }

    void ExtensionSync::saveInstalledVersions() const {
        // A small file rewritten whole; a failed write only means a later update may say "installed".
        auto versions = nlohmann::json::object();
        for (const auto& [id, version] : installedVersions) {
            versions[id] = version;
        }
        std::ofstream file(INSTALLED_VERSIONS_FILE, std::ios::binary | std::ios::trunc);
        if (!file || !(file << nlohmann::json{{"versions", std::move(versions)}}.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace))) {
            spdlog::warn("extension_versions_file_not_written path={}", INSTALLED_VERSIONS_FILE);
        }
    }

    void ExtensionSync::report(const nlohmann::json& argStatus, bool argSyncFailed, const std::set<std::string>& argInstalled) {
        // Counts only the extensions this game sent; bundled and manual ones are cached but not counted. Each
        // plugin gets one plain line for a new install, update or problem, once per outcome in a game session.
        std::size_t enabled = 0;
        std::size_t failed = 0;
        std::size_t incompatible = 0;
        std::size_t waiting = 0;
        std::size_t hidden = 0;
        std::vector<std::string> details;
        std::string summary;
        {
            std::lock_guard lock(mutex);
            for (const auto& [id, entry] : argStatus.items()) {
                if (entry.is_object()) {
                    statusCache[id] = entry;
                }
            }
            loadInstalledVersions();
            bool versionsChanged = false;
            std::map<std::string, std::string> keptVersions;
            for (const auto& extension : extensions) {
                const auto found = statusCache.find(extension.id);
                const auto entry = found == statusCache.end() ? nlohmann::json::object() : found->second;
                const auto state = entry.value("state", std::string("unknown"));
                if (state == "enabled") {
                    ++enabled;
                } else if (state == "failed") {
                    ++failed;
                } else if (state == "incompatible" || state == "missing_plugin") {
                    ++incompatible;
                } else if (state == "pending") {
                    ++waiting;
                }
                const auto previous = installedVersions.find(extension.id);
                const auto previousVersion = previous == installedVersions.end() ? std::string() : previous->second;
                if (!argSyncFailed) {
                    const auto name = extension.name.empty() ? extension.id : extension.name;
                    const auto line = takeNotice(extension.id, noticeLine(name, entry, extension.missing, argInstalled.contains(extension.id), previousVersion));
                    if (!line.empty() && details.size() < MAX_DETAIL_LINES) {
                        details.push_back(line);
                    } else if (!line.empty()) {
                        ++hidden;
                    }
                }
                // The version the server runs from this game's mod, so the next install of a newer one says "updated to".
                const auto runningVersion = entry.contains("version") && entry["version"].is_string() ? entry["version"].get<std::string>() : std::string();
                const bool running = (state == "enabled" || state == "user_disabled") && entry.value("source", std::string()) == "mod";
                keptVersions[extension.id] = running && !runningVersion.empty() ? runningVersion : previousVersion;
                versionsChanged = versionsChanged || keptVersions[extension.id] != previousVersion;
            }
            // Plugins no longer in the game are forgotten, which also keeps the file bounded by the scan limit.
            std::erase_if(keptVersions, [](const auto& argEntry) { return argEntry.second.empty(); });
            if (versionsChanged || keptVersions.size() != installedVersions.size()) {
                installedVersions = std::move(keptVersions);
                saveInstalledVersions();
            }

            if (argSyncFailed) {
                summary = "CHIM: plugin sync failed, it will retry on the next connect.";
            } else {
                summary = std::format("CHIM: {} plugin{} running", enabled, enabled == 1 ? "" : "s");
                if (failed + incompatible > 0) {
                    summary += std::format(", {} need{} attention", failed + incompatible, failed + incompatible == 1 ? "s" : "");
                }
                if (waiting > 0) {
                    summary += std::format(", {} waiting", waiting);
                }
                summary += ".";
            }
            // The same outcome after a reconnect is not shown again.
            if (summary == lastSummary && details.empty() && hidden == 0) {
                summary.clear();
            } else {
                lastSummary = summary;
            }
        }
        spdlog::info("extension_sync_done enabled={} failed={} incompatible={} pending={} installed={} sync_failed={}", enabled, failed, incompatible,
            waiting, argInstalled.size(), argSyncFailed);
        if (!argSyncFailed) {
            announceReady();
        }
        if (extensions.empty() || summary.empty()) {
            return;
        }

        std::vector<std::string> lines;
        lines.push_back(std::move(summary));
        lines.insert(lines.end(), details.begin(), details.end());
        if (hidden > 0) {
            lines.push_back(std::format("CHIM: {} more plugin message{} - see Settings > Server Plugins", hidden, hidden == 1 ? "" : "s"));
        }
        showLines(std::move(lines));
    }

    void ExtensionSync::showLines(std::vector<std::string> argLines) {
        // DebugNotification is engine work, so it runs as a game task, and only once a game is on screen.
        {
            std::lock_guard lock(mutex);
            if (!hudReady) {
                // Each plugin line is shown once, so lines kept from an earlier sync stay; the oldest go past the limit.
                pendingLines.insert(pendingLines.end(), std::make_move_iterator(argLines.begin()), std::make_move_iterator(argLines.end()));
                if (pendingLines.size() > MAX_PENDING_LINES) {
                    pendingLines.erase(pendingLines.begin(), pendingLines.end() - static_cast<std::ptrdiff_t>(MAX_PENDING_LINES));
                }
                return;
            }
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::error("extension_sync_notice_skipped reason=no_task_interface");
            return;
        }
        for (const auto& line : argLines) {
            spdlog::info("extension_sync_notice text=\"{}\"", line);
        }
        GameTask::add(tasks, [lines = std::move(argLines)]() {
            for (const auto& line : lines) {
                RE::DebugNotification(line.c_str(), nullptr, false);
            }
        });
    }
}
