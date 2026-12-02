// Plugin manifest and rid formatting. See ReferenceResolver.h.

#include "features/references/ReferenceResolver.h"

#include "net/ApiClient.h"

#include <charconv>
#include <format>

namespace chim {
    void ReferenceResolver::sendPluginManifest(std::function<void()> argOnAccepted) {
        // The manifest is built here, on the game thread, because TESDataHandler is engine data;
        // only the finished JSON goes to the network worker.
        dataLoaded = true;
        auto manifest = buildManifest();
        if (manifest.is_null()) {
            return;
        }
        const auto pluginCount = manifest["plugins"].size();
        const bool queued = ApiClient::get().post(MANIFEST_PATH, std::move(manifest), [pluginCount, onAccepted = std::move(argOnAccepted)](const ApiResponse& argResponse) {
            if (argResponse.status == 200) {
                const auto stored = argResponse.body.is_object() ? argResponse.body.value("plugins", 0) : 0;
                spdlog::info("plugin_manifest_synchronized sent={} stored={}", pluginCount, stored);
                if (onAccepted) {
                    onAccepted();
                }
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

    RE::FormID ReferenceResolver::localFormId(RE::FormID argFormId) {
        // Same split as owningPlugin(): FE xxx yyy keeps yyy, any other prefix keeps the low six digits.
        return (argFormId >> 24) == 0xFE ? (argFormId & 0xFFF) : (argFormId & 0xFFFFFF);
    }

    bool ReferenceResolver::isRuntimeForm(RE::FormID argFormId) {
        // FF is the load order slot the engine reserves for forms it creates, such as PlaceAtMe copies.
        return (argFormId >> 24) == 0xFF;
    }

    std::optional<RE::FormID> ReferenceResolver::parseRid(std::string_view argText) {
        // from_chars accepts no sign or prefix, so "0x14" and "-1" are refused like other junk.
        RE::FormID formId = 0;
        if (argText.empty() || argText.size() > 8) {
            return std::nullopt;
        }
        const auto [end, error] = std::from_chars(argText.data(), argText.data() + argText.size(), formId, 16);
        if (error != std::errc() || end != argText.data() + argText.size()) {
            return std::nullopt;
        }
        return formId;
    }

    RE::Actor* ReferenceResolver::findActor(std::string_view argPlugin, RE::FormID argLocalFormId) {
        // LookupForm places the local FormID in the plugin's current load order slot, normal or light.
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler || argPlugin.empty()) {
            return nullptr;
        }
        return dataHandler->LookupForm<RE::Actor>(argLocalFormId, argPlugin);
    }

    RE::Actor* ReferenceResolver::findActor(RE::FormID argFormId) {
        // A runtime FormID is already complete; it only has to exist and be an actor.
        return RE::TESForm::LookupByID<RE::Actor>(argFormId);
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
