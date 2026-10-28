// Plugin manifest and rid formatting. See ReferenceResolver.h.

#include "features/references/ReferenceResolver.h"

#include "net/ApiClient.h"

#include <format>

namespace chim {
    void ReferenceResolver::sendPluginManifest() {
        // The manifest is built here, on the game thread, because TESDataHandler is engine data;
        // only the finished JSON goes to the network worker.
        dataLoaded = true;
        auto manifest = buildManifest();
        if (manifest.is_null()) {
            return;
        }
        const auto pluginCount = manifest["plugins"].size();
        const bool queued = ApiClient::get().post(MANIFEST_PATH, std::move(manifest), [pluginCount](const ApiResponse& argResponse) {
            if (argResponse.status == 200) {
                const auto stored = argResponse.body.is_object() ? argResponse.body.value("plugins", 0) : 0;
                spdlog::info("plugin_manifest_synchronized sent={} stored={}", pluginCount, stored);
            } else if (argResponse.status == 0) {
                spdlog::warn("plugin_manifest_failed reason=no_response error={}", argResponse.error);
            } else {
                const auto error = argResponse.body.is_object() && argResponse.body.contains("error") ? argResponse.body["error"].dump() : "";
                spdlog::warn("plugin_manifest_rejected status={} error={}", argResponse.status, error);
            }
        });
        if (queued) {
            spdlog::info("plugin_manifest_queued plugins={}", pluginCount);
        }
    }

    void ReferenceResolver::sendPluginManifestIfDataLoaded() {
        // A socket that connects during the loading screen is covered by the kDataLoaded send.
        if (dataLoaded) {
            sendPluginManifest();
        }
    }

    std::string ReferenceResolver::toRid(RE::FormID argFormId) {
        // 0x14 becomes "00000014", the exact form the server stores and returns.
        return std::format("{:08X}", argFormId);
    }

    std::string ReferenceResolver::owningPlugin(RE::FormID argFormId) {
        // The prefix is the only reliable owner: a form's source file list may start with a plugin
        // that only overrides it (seen with USSEP and Alternate Start on Skyrim.esm references).
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            return {};
        }
        const auto      prefix = argFormId >> 24;
        const RE::TESFile* file = nullptr;
        if (prefix == 0xFE) {
            file = dataHandler->LookupLoadedLightModByIndex(static_cast<std::uint16_t>((argFormId >> 12) & 0xFFF));
        } else if (prefix < 0xFE) {
            file = dataHandler->LookupLoadedModByIndex(static_cast<std::uint8_t>(prefix));
        }
        return file ? std::string(file->GetFilename()) : std::string();
    }

    nlohmann::json ReferenceResolver::buildManifest() {
        // The data handler's compiled file lists hold only the loaded plugins, already in load order.
        // On Skyrim VR there is no light plugin list, so it is skipped when absent.
        const auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            spdlog::error("plugin_manifest_skipped reason=no_data_handler");
            return nullptr;
        }

        auto plugins = nlohmann::json::array();
        const auto* const* mods = dataHandler->GetLoadedMods();
        for (std::uint32_t index = 0; mods && index < dataHandler->GetLoadedModCount(); ++index) {
            if (const auto* file = mods[index]) {
                plugins.push_back({{"name", std::string(file->GetFilename())}, {"compile_index", file->GetCompileIndex()}});
            }
        }
        const auto* const* lightMods = dataHandler->GetLoadedLightMods();
        for (std::uint32_t index = 0; lightMods && index < dataHandler->GetLoadedLightModCount(); ++index) {
            if (const auto* file = lightMods[index]) {
                plugins.push_back({{"name", std::string(file->GetFilename())}, {"is_light", true}, {"small_file_compile_index", file->GetSmallFileCompileIndex()}});
            }
        }
        return {{"type", "plugins.manifest"}, {"plugins", std::move(plugins)}};
    }
}
