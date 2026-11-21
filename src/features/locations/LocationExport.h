// Location export: sends every BGSLocation of the load order to the server's location catalog,
// with its parent, keywords, cleared flag and marker references (the five BGSLocationRefType
// special refs and the world and horse markers) with their cell, worldspace and position. The
// server stores them by plugin and local FormID and works out hierarchy, holds and map positions.
// Started from the Utilities window; a single location is also sent the first time the player
// enters it in a session, so locations added by mods appear without a full export.
// Replaces the previous CHIM plugin's sendLocationFast and getLocationCenterMarker (Plugin/Papyrus.cpp).

#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <unordered_set>

namespace chim {
    // Single shared export. Every public method runs on the game thread; uploads run on the ApiClient
    // worker and hand their answers back to the game thread, so the export's state is only touched there.
    class LocationExport {
    public:
        static constexpr auto BATCH_PATH = "/api/v1/locations/batch";
        static constexpr auto UPSERT_PATH = "/api/v1/locations/upsert";
        // Records per request. The server takes at most 200; 100 keeps each request small and each
        // game-thread slice short.
        static constexpr std::size_t BATCH_SIZE = 100;
        // The server's limits per record; anything beyond is left out rather than refused.
        static constexpr std::size_t MAX_MARKERS = 32;
        static constexpr std::size_t MAX_KEYWORDS = 64;
        static constexpr std::size_t MAX_NAME_BYTES = 255;
        // Parents looked through for a named one; the server walks at most 16 levels as well.
        static constexpr std::size_t MAX_PARENT_DEPTH = 16;

        // What the Utilities window shows. Counts cover the current or last export.
        struct Progress {
            bool        running = false;
            // Named locations in the load order.
            std::size_t total = 0;
            // Locations sent so far, whatever the answer.
            std::size_t sent = 0;
            // Locations the server stored (new, changed or already up to date).
            std::size_t stored = 0;
            // Locations the server refused, or that were in a batch that failed.
            std::size_t refused = 0;
            std::string message;
        };

        // Called on the game thread each time the progress changes.
        using ProgressHandler = std::function<void(const Progress&)>;

        // Returns the shared export.
        static LocationExport& get();

        // Sets who hears about progress (the Utilities window). Call once, before start().
        void setProgressHandler(ProgressHandler argHandler);

        // Starts an export unless one is running.
        void start();

        // Stops after the batch that is on its way; locations already stored stay on the server.
        void stop();

        // Returns the latest progress, such as for a window that just opened.
        const Progress& getProgress() const { return progress; }

        // Sends argLocation once per game session (process), before the location event that names it,
        // so the server can give that event its stable location ID. ApiClient keeps the order.
        void sendOnFirstEntry(RE::BGSLocation* argLocation);

        // True when the location has a full name. Unnamed locations are neither exported nor sent on entry.
        static bool isNamed(const RE::BGSLocation* argLocation);

        // Builds the record the server expects for one location. Game thread: reads engine objects.
        static nlohmann::json recordOf(RE::BGSLocation* argLocation);

        // Describes a worldspace and whether it shows its parent's map (the walled cities in Tamriel).
        // Game thread. Also used by NamedPlaces, so a place names its worldspace the way a marker does.
        static nlohmann::json worldspaceOf(RE::TESWorldSpace* argWorldspace);

    private:
        LocationExport() = default;

        // Builds one marker: the reference's rid and, when the reference is in memory, its cell,
        // worldspace, position and disabled flag. Game thread.
        static nlohmann::json markerOf(const char* argType, RE::FormID argRefId);

        // The nearest parent with a name, skipping unnamed ones, or null when there is none.
        static const RE::BGSLocation* namedParentOf(const RE::BGSLocation* argLocation);

        // The marker type name of a BGSLocationRefType, or null for types the server does not use.
        static const char* markerTypeOf(RE::FormID argRefTypeId);

        // An editor ID the server accepts: 1 to 255 printable characters without spaces; else empty.
        static std::string usableEditorId(const char* argEditorId);

        // Game thread: builds the next batch and queues it, or ends the export when none is left.
        void sendNextBatch();

        // Game thread: one batch was answered; counts it and continues.
        void onBatchAnswered(std::uint64_t argRunId, std::size_t argCount, int argStatus, bool argConnected, std::size_t argStored,
            std::size_t argRefused, const std::string& argError);

        // Game thread: marks the export finished, tells the window and shows a notification.
        void finish(const std::string& argMessage);

        // Game thread: passes the progress to the handler.
        void report();

        ProgressHandler               onProgress;
        Progress                      progress;
        std::deque<RE::FormID>        queue;
        // Locations already sent in this process, by the export or on first entry.
        std::unordered_set<RE::FormID> sentThisSession;
        std::string                   exportId;
        std::size_t                   sequence = 0;
        // Changes with every start, so late answers of an older export are ignored.
        std::uint64_t                 runId = 0;
        bool                          stopRequested = false;
    };
}
