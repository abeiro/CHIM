// Reads the extension folders a mod installs in Data/SKSE/Plugins/CHIM/Extensions/<id>/ and describes
// each one for the sync request: manifest id and version, the file list with SHA-256 hashes, the folder
// hash, missing game plugins and any problem found. It touches no game objects, so it runs on a
// background thread. The rules are in docs/extensions/layout.md and docs/extensions/sync.md.

#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // One file of an extension folder, as listed and uploaded.
    struct ExtensionFile {
        // Relative path with / separators, UTF-8.
        std::string           path;
        std::filesystem::path fullPath;
        std::uint64_t         size = 0;
        // 64 lowercase hex digits.
        std::string           sha256;
    };

    // One scanned extension folder.
    struct ScannedExtension {
        std::string                id;
        // From the manifest; empty when the manifest could not be read.
        std::string                version;
        // The manifest's display name for HUD lines; empty when the manifest has none.
        std::string                name;
        std::filesystem::path      folder;
        std::vector<ExtensionFile> files;
        std::uint64_t              size = 0;
        // The generated file list in sha256sum format; the folder hash is its SHA-256.
        std::string                listing;
        // Empty while error is set.
        std::string                folderHash;
        // Plugin and SKSE names from requires that are not loaded.
        std::vector<std::string>   missing;
        // A reason from sync.md, such as bad_manifest, bad_layout or too_large.
        std::optional<std::string> error;
    };

    // What the scan needs to know about the running game, collected on the game thread first.
    struct ExtensionScanInput {
        std::filesystem::path root;
        // The hash cache file; an empty path turns the cache off.
        std::filesystem::path cacheFile;
        // Loaded game plugin file names, lowercase.
        std::vector<std::string> loadedPlugins;
        // Answers whether an SKSE plugin with that name is loaded. Called on the scan thread.
        std::function<bool(const std::string&)> isSksePluginLoaded;
    };

    // Scans extension folders and builds the sync request entries.
    class ExtensionScan {
    public:
        static constexpr std::size_t   MAX_EXTENSIONS = 128;
        static constexpr std::size_t   MAX_FILES = 5000;
        static constexpr std::uint64_t MAX_FILE_BYTES = 16ull * 1024 * 1024;
        static constexpr std::uint64_t MAX_FOLDER_BYTES = 64ull * 1024 * 1024;
        static constexpr std::size_t   MAX_PATH_BYTES = 240;
        static constexpr std::size_t   MAX_MANIFEST_BYTES = 64 * 1024;
        // The name the generated list is uploaded under. A real file with this name at the folder root is ignored.
        static constexpr auto          LISTING_NAME = "checksums.sha256";
        static constexpr auto          MANIFEST_NAME = "extension.json";

        // Scans every extension folder under argInput.root, at most MAX_EXTENSIONS in ASCII order, and
        // rewrites the hash cache. Logs every folder it reads, ignores or refuses.
        static std::vector<ScannedExtension> run(const ExtensionScanInput& argInput);

        // One entry of extensions[] in the sync request.
        static nlohmann::json syncEntry(const ScannedExtension& argExtension);

        // SHA-256 of argBytes as 64 lowercase hex digits, or nothing when hashing failed.
        static std::optional<std::string> sha256(const std::string& argBytes);
    };
}
