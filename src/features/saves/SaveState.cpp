// Save timeline and playthrough ID. See SaveState.h.

#include "features/saves/SaveState.h"

#include "core/LoadEpoch.h"
#include "core/Uuid.h"
#include "net/ApiClient.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <thread>

namespace chim {
    bool SaveState::install() {
        // SKSE calls these on the main thread: onSave while writing a save, onRevert before a load
        // or a new game, and onLoad for each record of the loaded save's co-save. The retry timer
        // lives for the whole process (detached), like NpcRegistration's periodic check.
        auto* serialization = SKSE::GetSerializationInterface();
        if (!serialization) {
            spdlog::error("save_state_disabled reason=no_serialization_interface");
            return false;
        }
        serialization->SetUniqueID(COSAVE_ID);
        serialization->SetSaveCallback(onSave);
        serialization->SetLoadCallback(onLoad);
        serialization->SetRevertCallback(onRevert);
        try {
            std::thread(runTimer).detach();
        } catch (const std::system_error& argError) {
            spdlog::error("save_state_retry_timer_disabled code={}", argError.code().value());
        }
        return true;
    }

    void SaveState::setReadyHandler(std::function<void()> argHandler) {
        // Set once at start-up, before any game loads.
        readyHandler = std::move(argHandler);
    }

    void SaveState::invalidate(const char* argReason) {
        // Order matters: ready ends and the epoch moves before queued requests are withdrawn, so the
        // API worker can never send old work under the new epoch. The last epoch is never played: it
        // still withdraws the old game's work, then latches, so the counter never wraps or repeats.
        LoadEpoch::readyEpoch = 0;
        if (epochUnused || epochExhausted) {
            return;
        }
        const auto next = LoadEpoch::latest.load() + 1;
        LoadEpoch::latest = next;
        epochUnused = true;
        if (next == TERMINAL_EPOCH) {
            epochExhausted = true;
            spdlog::critical("save_state_epoch_exhausted epoch={}", next);
        }
        ApiClient::get().withdrawStale();
        spdlog::info("load_epoch_started epoch={} reason={}", next, argReason);
        apply(sync.invalidate(next, SaveSync::Clock::now()));
        consumeLostAnswer();
    }

    void SaveState::onNewGame() {
        // The server notices a new playthrough at its first save or load; a save/created starting a
        // load right away is the earliest point the game allows.
        invalidate("new_game");
        currentPlaythroughId = Uuid::random();
        spdlog::info("playthrough_created playthrough_id={}", currentPlaythroughId);
        activate(true, currentGamets());
    }

    void SaveState::onGameLoaded() {
        // onLoad already ran for this save. Without a stored ID the save predates this feature, so
        // it starts a new playthrough; its gamets is then unknown and the current time is sent.
        if (currentPlaythroughId.empty()) {
            currentPlaythroughId = Uuid::random();
            spdlog::info("playthrough_created playthrough_id={} reason=save_without_state", currentPlaythroughId);
        }
        activate(false, loadedGamets >= 0 ? loadedGamets : currentGamets());
    }

    void SaveState::activate(bool argNewGame, std::int64_t argGamets) {
        // Each load gets its own client_load_id, even a reload of the same save; nothing about the
        // server's counters is taken from the co-save. After the last epoch no load starts again.
        if (epochExhausted) {
            spdlog::critical("save_sync_activation_refused reason=epoch_exhausted");
            return;
        }
        epochUnused = false;
        apply(sync.activate(LoadEpoch::current(), argNewGame, currentPlaythroughId, argGamets, Uuid::random(), SaveSync::Clock::now()));
        consumeLostAnswer();
    }

    bool SaveState::isTimelineReady() {
        // The published epoch; only SaveState writes it.
        return LoadEpoch::ready() != 0;
    }

    const std::string& SaveState::playthroughId() {
        // Plain read; only the main thread writes and reads it.
        return currentPlaythroughId;
    }

    std::optional<ConfirmedLoadOrigin> SaveState::confirmedOrigin(std::uint64_t argEpoch) {
        // Game thread. An epoch is never reused and commits at most one fence, so asking for the
        // original epoch cannot return a newer load. SaveSync hands out a copy.
        if (epochExhausted || !LoadEpoch::isReady(argEpoch) || argEpoch != LoadEpoch::current()) {
            return std::nullopt;
        }
        {
            std::lock_guard lock(withheldMutex);
            if (argEpoch == originWithheldEpoch) {
                return std::nullopt;
            }
        }
        return sync.confirmedOrigin(argEpoch);
    }

    std::string SaveState::originProblem() {
        // Game thread; describes the ready epoch.
        if (!isTimelineReady()) {
            return "Not connected to a game session yet.";
        }
        bool withheld = false;
        {
            std::lock_guard lock(withheldMutex);
            withheld = LoadEpoch::ready() == originWithheldEpoch;
        }
        if (sync.originRefused() || withheld) {
            return ORIGIN_REQUIRED_NOTICE;
        }
        if (!sync.originSupported()) {
            return ORIGIN_UNSUPPORTED_NOTICE;
        }
        return "Not connected to a game session yet.";
    }

    bool SaveState::onDialogueStaleLoad(const ConfirmedLoadOrigin& argOrigin) {
        // A superseded epoch, another triple, a blocked or exhausted state: nothing changes. An
        // exception while deciding fails closed like any other SaveSync decision.
        if (epochExhausted || argOrigin.localEpoch != LoadEpoch::current() || !sync.holdsOrigin(argOrigin)) {
            spdlog::info("dialogue_stale_load_ignored epoch={} current={}", argOrigin.localEpoch, LoadEpoch::current());
            return false;
        }
        runGuarded("dialogue_stale_load", []() {
            apply(sync.recheckActivation(SaveSync::Clock::now()));
            consumeLostAnswer();
        });
        return true;
    }

    bool SaveState::onDialogueOriginRequired(const ConfirmedLoadOrigin& argOrigin) {
        // A protocol refusal: no activation check, no retry, no replay.
        if (epochExhausted || argOrigin.localEpoch != LoadEpoch::current() || !sync.holdsOrigin(argOrigin)) {
            spdlog::info("dialogue_origin_required_ignored epoch={} current={}", argOrigin.localEpoch, LoadEpoch::current());
            return false;
        }
        sync.refuseOrigin();
        return true;
    }

    void SaveState::onDialogueRefusalUndelivered(std::uint64_t argEpoch, bool argStaleLoad) {
        // Any thread; reads only the epoch atomics. Like reportLostAnswer, a newer confirmed load is
        // never touched: epochs only grow, so an older refusal never replaces a newer withheld epoch,
        // and ready is revoked only while it is still argEpoch. apply() checks the same record under
        // the same lock before publishing, so a later answer of argEpoch cannot bring ready back.
        if (argEpoch == 0) {
            return;
        }
        bool revoked = false;
        {
            std::lock_guard lock(withheldMutex);
            originWithheldEpoch = std::max(originWithheldEpoch, argEpoch);
            if (argStaleLoad) {
                readyWithheldEpoch = std::max(readyWithheldEpoch, argEpoch);
                auto expected = argEpoch;
                revoked = LoadEpoch::readyEpoch.compare_exchange_strong(expected, 0);
            }
        }
        spdlog::error("dialogue_origin_withheld epoch={} reason={} ready_revoked={} origin_withheld=true recheck=not_run", argEpoch,
            argStaleLoad ? "stale_load" : "origin_required", revoked);
    }

    std::int64_t SaveState::currentGamets() {
        // GameDaysPassed is a float of days; rounding gives a stable integer for the same moment.
        const auto* calendar = RE::Calendar::GetSingleton();
        if (!calendar) {
            return 0;
        }
        return std::llround(static_cast<double>(calendar->GetCurrentGameTime()) * GAMETS_PER_DAY);
    }

    void SaveState::onSave(SKSE::SerializationInterface* argInterface) {
        // The gamets written here is the exact value sent with save/created, because save/loaded
        // must send it back unchanged when this save is loaded. The server hears of the save only
        // through SaveSync, after the load was confirmed; a save never makes the game ready. After the
        // last epoch the co-save is still written, but the server is no longer told.
        if (currentPlaythroughId.empty()) {
            currentPlaythroughId = Uuid::random();
            spdlog::info("playthrough_created playthrough_id={} reason=first_save", currentPlaythroughId);
        }
        const auto gamets = currentGamets();
        std::array<char, 36> id{};
        currentPlaythroughId.copy(id.data(), id.size());
        if (!argInterface->OpenRecord(RECORD_TYPE, RECORD_VERSION) || !argInterface->WriteRecordData(id.data(), static_cast<std::uint32_t>(id.size())) ||
            !argInterface->WriteRecordData(&gamets, sizeof(gamets))) {
            spdlog::error("save_state_write_failed playthrough_id={}", currentPlaythroughId);
        }
        if (epochExhausted) {
            spdlog::warn("save_sync_save_unsynchronized gamets={} reason=epoch_exhausted", gamets);
            return;
        }
        apply(sync.addSave(LoadEpoch::current(), currentPlaythroughId, gamets, SaveSync::Clock::now()));
    }

    void SaveState::onLoad(SKSE::SerializationInterface* argInterface) {
        // Reads the one record this plugin writes; other types or versions are skipped, so a newer
        // record version never crashes an older plugin.
        std::uint32_t type = 0;
        std::uint32_t version = 0;
        std::uint32_t length = 0;
        while (argInterface->GetNextRecordInfo(type, version, length)) {
            if (type != RECORD_TYPE || version != RECORD_VERSION) {
                spdlog::warn("save_state_record_skipped type={:08X} version={}", type, version);
                continue;
            }
            std::array<char, 36> id{};
            std::int64_t         gamets = -1;
            if (argInterface->ReadRecordData(id.data(), static_cast<std::uint32_t>(id.size())) != id.size() ||
                argInterface->ReadRecordData(&gamets, sizeof(gamets)) != sizeof(gamets)) {
                spdlog::error("save_state_read_failed");
                continue;
            }
            currentPlaythroughId.assign(id.data(), id.size());
            loadedGamets = gamets;
            spdlog::info("save_state_loaded playthrough_id={} gamets={}", currentPlaythroughId, loadedGamets);
        }
    }

    void SaveState::onRevert(SKSE::SerializationInterface*) {
        // The previous game is gone. kPreLoadGame or kNewGame normally started the epoch already, in
        // which case this keeps it.
        invalidate("revert");
        currentPlaythroughId.clear();
        loadedGamets = -1;
    }

    void SaveState::apply(SaveSync::Actions argActions) {
        // 1. Ready is revoked or published (only the epoch SaveSync confirmed, and only while no newer
        //    epoch started).
        // 2. The player's diagnostic and the ready handler run once ready is visible.
        // 3. The request is queued; its answer comes back through a game-thread task. A refused
        //    queue is reported at once, since no answer will come.
        // After the last epoch nothing can recover in this process, so whatever an old answer, loss or
        // tick decided is dropped: ready stays off, nothing is sent or retried, and every claim is
        // retired so later answers and losses of a request already out are ignored.
        while (true) {
            if (epochExhausted) {
                LoadEpoch::readyEpoch = 0;
                retryWaiting = false;
                delivery.retireAll();
                if (argActions.send) {
                    spdlog::warn("save_sync_request_dropped id={} reason=epoch_exhausted", argActions.send->id);
                }
                return;
            }
            if (argActions.revokeReady) {
                LoadEpoch::readyEpoch = 0;
            }
            if (argActions.publishReady && argActions.readyEpoch == LoadEpoch::current()) {
                std::lock_guard lock(withheldMutex);
                if (argActions.readyEpoch != readyWithheldEpoch) {
                    LoadEpoch::readyEpoch = argActions.readyEpoch;
                } else {
                    spdlog::warn("save_sync_ready_withheld epoch={} reason=dialogue_refusal_undelivered", argActions.readyEpoch);
                }
            }
            if (!argActions.diagnostic.empty()) {
                RE::DebugNotification(argActions.diagnostic.c_str(), nullptr, false);
            }
            if (argActions.runContinuation && readyHandler && LoadEpoch::isReady(argActions.readyEpoch)) {
                readyHandler();
            }
            retryWaiting = sync.waitsForRetry();
            if (!argActions.send) {
                return;
            }
            auto       request = std::move(*argActions.send);
            const auto requestId = request.id;
            // The one request out and the epoch it is sent in, claimed once by its answer or its loss.
            delivery.open(requestId, LoadEpoch::current());
            auto onAnswer = [requestId](const ApiResponse& argResponse) {
                // API worker: only copies the answer and moves it to the game thread. When it cannot
                // get there, the loss is recorded for the game thread instead of dropped silently.
                // AddTask may throw after it queued the task; the claim lets only one of them settle.
                const auto* tasks = SKSE::GetTaskInterface();
                if (!tasks) {
                    reportLostAnswer(requestId, "no_task_interface");
                    return;
                }
                try {
                    tasks->AddTask([requestId, answer = SaveSyncAnswer{argResponse.status, argResponse.body, argResponse.withdrawn}]() {
                        runGuarded("answer", [&]() {
                            if (!delivery.retire(requestId)) {
                                spdlog::info("save_sync_stale_answer_ignored request={}", requestId);
                                return;
                            }
                            apply(sync.onAnswer(requestId, answer, SaveSync::Clock::now()));
                        });
                    });
                } catch (const std::exception& argError) {
                    spdlog::error("save_sync_add_task_failed request={} error={}", requestId, argError.what());
                    reportLostAnswer(requestId, "add_task_failed");
                } catch (...) {
                    spdlog::error("save_sync_add_task_failed request={} error=unknown", requestId);
                    reportLostAnswer(requestId, "add_task_failed");
                }
            };
            auto& api = ApiClient::get();
            spdlog::info("save_sync_request id={} method={} path={}", requestId, request.isGet ? "GET" : "POST", request.path);
            const bool queued = request.isGet ? api.get(request.path, std::move(onAnswer), request.originEpoch)
                                              : api.post(request.path, std::move(request.body), std::move(onAnswer), request.originEpoch);
            if (queued) {
                return;
            }
            // A refused request never calls back; its claim ends here.
            if (!delivery.retire(requestId)) {
                return;
            }
            argActions = sync.onQueueRefused(requestId, SaveSync::Clock::now());
        }
    }

    void SaveState::runTimer() {
        // Never touches the game or the network: it only queues one tick task at a time, and only
        // while a retry waits or a lost answer must be settled. Without the task interface the game
        // simply stays not ready; the tick is queued once the interface is there again.
        while (true) {
            std::this_thread::sleep_for(RETRY_TICK);
            const auto* tasks = SKSE::GetTaskInterface();
            if (!tasks || (!retryWaiting.load() && !delivery.hasLost()) || tickQueued.exchange(true)) {
                continue;
            }
            try {
                tasks->AddTask([]() {
                    tickQueued = false;
                    runGuarded("tick", []() {
                        consumeLostAnswer();
                        apply(sync.tick(SaveSync::Clock::now()));
                    });
                });
            } catch (const std::exception& argError) {
                tickQueued = false;
                spdlog::error("save_sync_tick_failed error={}", argError.what());
            }
        }
    }

    void SaveState::reportLostAnswer(std::uint64_t argRequestId, const char* argReason) {
        // Any thread. Acts only when it takes the claim of the still unsettled request: readiness is
        // then revoked only if it is the epoch captured when that request was sent, so a newer
        // confirmed load is never touched. A settled, stale or unknown request changes nothing.
        // Everything else (SaveSync, strings, the epoch counter) waits for the game thread.
        const auto claim = delivery.reportLost(argRequestId);
        if (!claim) {
            spdlog::info("save_sync_answer_lost_ignored request={} reason={}", argRequestId, argReason);
            return;
        }
        spdlog::error("save_sync_answer_lost request={} reason={} epoch={}", argRequestId, argReason, claim->epoch);
        auto expected = claim->epoch;
        LoadEpoch::readyEpoch.compare_exchange_strong(expected, 0);
    }

    void SaveState::consumeLostAnswer() {
        // Game thread: a recorded loss settles its request in SaveSync once.
        const auto claim = delivery.takeLost();
        if (claim) {
            apply(sync.onAnswerLost(claim->id, SaveSync::Clock::now()));
        }
    }

    void SaveState::runGuarded(const char* argWhere, const std::function<void()>& argWork) {
        // Game thread. An exception must not escape an SKSE task or leave the request out stranded:
        // ready ends and synchronization blocks until a new load, keeping any uncertain record.
        std::string reason;
        try {
            argWork();
            return;
        } catch (const std::exception& argError) {
            reason = argError.what();
        } catch (...) {
            reason = "unknown";
        }
        LoadEpoch::readyEpoch = 0;
        spdlog::error("save_sync_task_failed where={} error={}", argWhere, reason);
        try {
            // SaveSync gives up whatever is out, so its late answer or loss must not settle it again.
            delivery.retireAll();
            apply(sync.fail(std::string(argWhere)));
        } catch (...) {
            spdlog::critical("save_sync_recovery_failed where={}", argWhere);
        }
    }
}
