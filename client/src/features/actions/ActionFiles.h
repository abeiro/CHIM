// Uploads the loose action CSV files of the game's Data folder, once per session. A modder ships Data/CHIM/<source>_actions.csv
// (format: docs/plugins/actions-csv.md); the server imports it as actions that run through the modder's own Papyrus script.
// Each session start reads the folder on a background thread and sends every file in one POST /api/v1/actions/import.
// The server keeps an action unchanged unless its import_version rose, so sending the same files again changes nothing.

#pragma once

#include <cstddef>

namespace chim {
    // Reads Data/CHIM/*_actions.csv and sends the files to the server.
    class ActionFiles {
    public:
        static constexpr auto IMPORT_PATH = "/api/v1/actions/import";
        static constexpr auto FOLDER = "Data/CHIM";
        static constexpr auto SUFFIX = "_actions.csv";
        // The server takes at most 16 files of 256 KiB each.
        static constexpr std::size_t MAX_FILES = 16;
        static constexpr std::size_t MAX_FILE_BYTES = 262144;
        // The encoded files stay under the server's 2 MiB body limit for this route, with room for the envelope.
        static constexpr std::size_t MAX_BODY_BYTES = 2097152 - 65536;

        // Game thread, when a session is ready: starts the background read and upload. Missing folder or files send nothing.
        static void uploadForSession();
    };
}
