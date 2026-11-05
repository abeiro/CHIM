// DLL side of the server SaveState: keeps the playthrough ID and the game time of each save in the
// SKSE co-save, and tells the server when the game saves or a save finishes loading, so the
// server's NPC data follows the save being played. It owns the local LoadEpoch and publishes it
// as ready only after the server's receipt confirmed the current load.

#pragma once

#include "features/saves/AnswerDelivery.h"
#include "features/saves/SaveSync.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>

namespace chim {
    // Owns the playthrough ID and the save timeline messages. Every method runs on the game's main
    // thread (SKSE messages, serialization callbacks and its own queued tasks), so the state needs no
    // lock; other threads only read the published LoadEpoch, except that the API worker reports a
    // lost answer through the locked AnswerDelivery record (reportLostAnswer).
    class SaveState {
    public:
        // Coarse wake-up for due retries. The timer thread only queues a game-thread task.
        static constexpr auto RETRY_TICK = std::chrono::seconds(1);
        // SKSE co-save identifiers: the plugin's unique ID and the record holding the save state.
        static constexpr std::uint32_t COSAVE_ID = 'CHIM';
        static constexpr std::uint32_t RECORD_TYPE = 'SAVE';
        static constexpr std::uint32_t RECORD_VERSION = 1;
        // gamets is in-game days times 10,000,000, the scale the CHIM server uses
        // (gamets * 0.0000024 = game hours).
        static constexpr double GAMETS_PER_DAY = 10'000'000.0;
        // The last local epoch. Reaching it withdraws the old game's work like any new epoch, but no
        // game is played in it: activation, save sync and ready stay off for the rest of the process.
        static constexpr std::uint64_t TERMINAL_EPOCH = std::numeric_limits<std::uint64_t>::max();

        // Registers the co-save callbacks and starts the retry timer. Must be called from the plugin
        // entry point. Returns false when SKSE offers no serialization interface; the playthrough ID
        // then lasts one session.
        static bool install();

        // Called once the server confirmed a load, on the game thread, for that load only: the
        // plugin manifest and NPC registration of the loaded game go out from here.
        static void setReadyHandler(std::function<void()> argHandler);

        // kPreLoadGame, kNewGame and onRevert: the game being played is about to be replaced.
        // Readiness ends at once and a new local epoch starts, so queued work of the old game is
        // withdrawn and late answers are dropped. Repeated calls before the next game starts keep
        // the same epoch. Once TERMINAL_EPOCH was reached, it only ends readiness.
        static void invalidate(const char* argReason);

        // kNewGame: creates a new playthrough ID and starts the load on the server (save/created
        // with starts_load). Ready follows the server's receipt, not this call.
        static void onNewGame();

        // kPostLoadGame (successful load): starts the load on the server (save/loaded with the
        // gamets stored in the save, and a fresh client_load_id even for the same save). A save made
        // before this feature gets a new playthrough ID and the current game time.
        static void onGameLoaded();

        // True only while the server's receipt confirms the load being played. Requests that place
        // data on the timeline wait for it; work that crosses threads keeps LoadEpoch::ready().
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

        // Starts the server load of the current epoch (save/created when argNewGame, else save/loaded).
        static void activate(bool argNewGame, std::int64_t argGamets);

        // Carries out what SaveSync decided: publishes or revokes ready, queues its request (an
        // answer comes back through a game-thread task), runs the ready handler, tells the player.
        // After TERMINAL_EPOCH it only keeps ready off and drops the actions, retries and claims.
        static void apply(SaveSync::Actions argActions);

        // Timer thread loop: queues one game-thread tick per second while a retry waits or a lost
        // answer waits to be settled.
        static void runTimer();

        // Any thread: the answer to argRequestId cannot reach the game thread. Only while that
        // request is still unsettled, records the loss for consumeLostAnswer() and revokes readiness
        // of the epoch captured when it was sent; otherwise changes nothing.
        static void reportLostAnswer(std::uint64_t argRequestId, const char* argReason);

        // Game thread: hands a recorded loss to SaveSync.
        static void consumeLostAnswer();

        // Game thread: runs argWork; an exception revokes readiness and blocks synchronization.
        static void runGuarded(const char* argWhere, const std::function<void()>& argWork);

        static inline std::string  currentPlaythroughId;
        // gamets read from the loaded save's co-save; -1 when the save had none.
        static inline std::int64_t loadedGamets = -1;
        static inline SaveSync     sync;
        // True right after invalidate() started an epoch that no game has used yet.
        static inline bool         epochUnused = false;
        // Set once invalidate() reached TERMINAL_EPOCH; never cleared.
        static inline bool         epochExhausted = false;
        static inline std::function<void()> readyHandler;
        // Set on the game thread when a retry waits; read by the timer thread.
        static inline std::atomic<bool> retryWaiting{false};
        static inline std::atomic<bool> tickQueued{false};
        // Claim of the one request out with the epoch it was sent in, and of a lost answer waiting
        // for the game thread; the only state the API worker changes besides revoking ready.
        static inline AnswerDelivery delivery;
    };
}
