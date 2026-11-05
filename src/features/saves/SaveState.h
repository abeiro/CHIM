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
#include <mutex>
#include <optional>
#include <string>

namespace chim {
    // Owns the playthrough ID and the save timeline messages. Every method runs on the game's main
    // thread (SKSE messages, serialization callbacks and its own queued tasks), so the state needs no
    // lock; other threads only read the published LoadEpoch, except that the API worker reports a
    // lost answer through the locked AnswerDelivery record (reportLostAnswer), and a dialogue refusal
    // that cannot reach the game thread withholds only its own epoch (onDialogueRefusalUndelivered).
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
        // What the player is told when a dialogue line cannot carry or lost its load identity.
        static constexpr auto ORIGIN_UNSUPPORTED_NOTICE = "This server does not support dialogue load identity. Update the client and server together.";
        static constexpr auto ORIGIN_REQUIRED_NOTICE =
            "The server did not receive the required load identity. Check that the client and server are a matching pair.";
        static constexpr auto STALE_LOAD_NOTICE =
            "The server rejected this line because the load did not match. Checking the current load; your line will not be resent.";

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

        // Game thread: a copy of the confirmed load of argEpoch, the original epoch the caller captured.
        // Empty unless argEpoch is still the ready epoch and the newest local one, its activation
        // receipt committed the fence in that same epoch, and the server supports dialogue origins.
        // Never answers for whichever load is current instead.
        static std::optional<ConfirmedLoadOrigin> confirmedOrigin(std::uint64_t argEpoch);

        // Game thread: why confirmedOrigin() of the ready epoch is empty, for the player.
        static std::string originProblem();

        // Game thread: the server refused a line of argOrigin as stale_load. Only when argOrigin is
        // still the committed load of the current epoch, ready ends and its activation is checked
        // again (SaveSync::recheckActivation). Returns whether it was that load; nothing is resent.
        static bool onDialogueStaleLoad(const ConfirmedLoadOrigin& argOrigin);

        // Game thread: the server refused a line of argOrigin as origin_required. When argOrigin is
        // still the current load, no dialogue origin is offered until a new load; save readiness
        // stays. Returns whether it was that load.
        static bool onDialogueOriginRequired(const ConfirmedLoadOrigin& argOrigin);

        // Any thread: a stale_load (argStaleLoad) or origin_required refusal of argEpoch could not reach
        // the game thread. No check is run and nothing is resent. The dialogue origin of argEpoch is
        // withheld; for stale_load, ready of argEpoch also ends and is never published again. Both hold
        // until a new load, since an epoch is never reused; a newer epoch is never touched.
        static void onDialogueRefusalUndelivered(std::uint64_t argEpoch, bool argStaleLoad);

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
        // Newest epochs withheld by an undelivered dialogue refusal: no origin, and for a stale_load no
        // ready. Under withheldMutex, so a publication on the game thread and a refusal on another
        // thread cannot interleave and leave ready published.
        static inline std::mutex    withheldMutex;
        static inline std::uint64_t originWithheldEpoch = 0;
        static inline std::uint64_t readyWithheldEpoch = 0;
    };
}
