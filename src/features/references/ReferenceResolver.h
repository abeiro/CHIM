// DLL side of the server ReferenceResolver: tells the server which plugins are loaded and at which
// index, and formats runtime FormIDs as the "rid" text the server turns into stable IDs.

#pragma once

#include <nlohmann/json.hpp>

#include <string>

namespace chim {
    // Sends the plugin manifest and formats runtime references.
    class ReferenceResolver {
    public:
        static constexpr auto MANIFEST_PATH = "/api/v1/plugins/manifest";

        // Reads the loaded plugins and queues POST /api/v1/plugins/manifest. Call on the game's main
        // thread. ApiClient sends requests in order, so the manifest reaches the server before any
        // request containing a rid that is queued after this call.
        static void sendPluginManifest();

        // Same as sendPluginManifest(), but only after the game data has loaded; before that the
        // plugin list is incomplete and kDataLoaded sends it anyway. Call on the game's main thread.
        static void sendPluginManifestIfDataLoaded();

        // Returns argFormId as the rid the server expects: 8 uppercase hexadecimal digits, always
        // sent as a JSON string, never as a number.
        static std::string toRid(RE::FormID argFormId);

        // Returns the file name of the plugin that owns argFormId, decoded from its load order prefix
        // exactly as the server decodes a rid (FE xxx for light plugins). Empty for FF run-time forms
        // or an unknown prefix. Call on the game's main thread.
        static std::string owningPlugin(RE::FormID argFormId);

    private:
        // Builds the manifest from TESDataHandler: normal plugins with compile_index and light
        // plugins with is_light and small_file_compile_index. Only loaded plugins are listed.
        static nlohmann::json buildManifest();

        // Set by the first sendPluginManifest(), which runs on kDataLoaded. Read and written only on
        // the game's main thread, so it needs no lock.
        static inline bool dataLoaded = false;
    };
}
