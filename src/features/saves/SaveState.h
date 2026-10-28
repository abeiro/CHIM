// DLL side of the server SaveState: keeps the playthrough ID and the game time of each save in the
// SKSE co-save, and tells the server when the game saves or a save finishes loading, so the
// server's NPC data follows the save being played.

#pragma once

#include <cstdint>
#include <string>

namespace chim {
    // Owns the playthrough ID and the save timeline messages. Every method runs on the game's main
    // thread (SKSE messages and serialization callbacks), so the state needs no lock.
    class SaveState {
    public:
        static constexpr auto CREATED_PATH = "/api/v1/save/created";
        static constexpr auto LOADED_PATH = "/api/v1/save/loaded";
        // SKSE co-save identifiers: the plugin's unique ID and the record holding the save state.
        static constexpr std::uint32_t COSAVE_ID = 'CHIM';
        static constexpr std::uint32_t RECORD_TYPE = 'SAVE';
        static constexpr std::uint32_t RECORD_VERSION = 1;
        // gamets is in-game days times 10,000,000, the scale the CHIM server uses
        // (gamets * 0.0000024 = game hours).
        static constexpr double GAMETS_PER_DAY = 10'000'000.0;

        // Registers the co-save callbacks. Must be called from the plugin entry point. Returns false
        // when SKSE offers no serialization interface; the playthrough ID then lasts one session.
        static bool install();

        // kNewGame: creates a new playthrough ID and sends save/created at once, so the server
        // switches to the new playthrough before any NPC is registered.
        static void onNewGame();

        // kPostLoadGame: sends save/loaded with the gamets stored in the loaded save. A save made
        // before this feature gets a new playthrough ID and the current game time.
        static void onGameLoaded();

        // True once the server has been told which save is being played (save/loaded or the first
        // save/created queued). Requests that place data on the timeline wait for it.
        static bool isTimelineReady();

        // Playthrough ID of the game being played; empty before a game starts or loads.
        static const std::string& playthroughId();

        // Current in-game time as gamets, or 0 before the calendar exists.
        static std::int64_t currentGamets();

    private:
        // Co-save callbacks, called by SKSE on the main thread while the game saves, loads, or
        // starts over. They have the signature SKSE expects.
        static void onSave(SKSE::SerializationInterface* argInterface);
        static void onLoad(SKSE::SerializationInterface* argInterface);
        static void onRevert(SKSE::SerializationInterface* argInterface);

        // Queues argPath with {type, playthrough_id, gamets} and logs the answer.
        static void post(const char* argPath, const char* argType, std::int64_t argGamets);

        // A random version 4 UUID in lowercase text.
        static std::string newPlaythroughId();

        static inline std::string  currentPlaythroughId;
        // gamets read from the loaded save's co-save; -1 when the save had none.
        static inline std::int64_t loadedGamets = -1;
        static inline bool         timelineReady = false;
    };
}
