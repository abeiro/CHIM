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

        // Returns argFormId as the rid the server expects: 8 uppercase hexadecimal digits, always
        // sent as a JSON string, never as a number.
        static std::string toRid(RE::FormID argFormId);

    private:
        // Builds the manifest from TESDataHandler: normal plugins with compile_index and light
        // plugins with is_light and small_file_compile_index. Only loaded plugins are listed.
        static nlohmann::json buildManifest();
    };
}
