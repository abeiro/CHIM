// Implements GameContext, the locally fenced game context, and ContextPublisher,
// which posts each new context revision to the server.

#include "context.h"

#include "json_http.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <exception>
#include <random>
#include <system_error>

namespace chim {
    namespace {
        constexpr auto PUBLISH_POLL = std::chrono::milliseconds(100);
        constexpr auto PUBLISH_RETRY_INITIAL = std::chrono::milliseconds(250);
        constexpr auto PUBLISH_RETRY_MAX = std::chrono::milliseconds(4000);
        constexpr auto PUBLISH_MAX_TIMEOUT = std::chrono::milliseconds(3000);

        // Gateway statuses (502/503/504) mean the app was briefly unavailable, so the post is retried.
        bool transientStatus(int argStatus) {
            return argStatus == 502 || argStatus == 503 || argStatus == 504;
        }
    }

    // Builds 32 lowercase hex characters from four std::random_device draws.
    std::string randomHexId() {
        std::random_device rd;
        std::string        id;
        id.reserve(32);
        for (int i = 0; i < 4; ++i) {
            char part[9]{};
            std::snprintf(part, sizeof(part), "%08x", static_cast<unsigned>(rd()));
            id += part;
        }
        return id;
    }

    // Picks the random game instance ID once for this process.
    GameContext::GameContext() :
        memberInstanceId(randomHexId()) {}

    // Tells the listener that the revision changed. Called only after the mutex is
    // released, so the listener may read the context.
    void GameContext::notifyChange() const {
        if (const auto listener = memberListener.load()) {
            listener();
        }
    }

    // Applies the new load state under the mutex, then notifies outside it.
    void GameContext::change(bool argReady, std::uint32_t argLoadGeneration, const char* argReason) {
        {
            std::lock_guard lock(memberMutex);
            changeLocked(argReady, argLoadGeneration, argReason);
        }
        notifyChange();
    }

    // Records the load state, drops the voice turn and moves the revision. The caller holds memberMutex.
    void GameContext::changeLocked(bool argReady, std::uint32_t argLoadGeneration, const char* argReason) {
        memberLoadGeneration = argLoadGeneration;
        memberReason = argReason;
        memberVoiceTurn = 0;
        // Invalidate first: becoming not ready clears the flag before the
        // revision moves, and becoming ready moves the revision before the flag
        // is set, so a concurrent isCurrent() can only err towards "changed".
        if (argReady) {
            memberRevision.fetch_add(1);
            memberReady.store(true);
        } else {
            memberReady.store(false);
            memberRevision.fetch_add(1);
        }
    }

    // Applies the connection change under the mutex, then notifies outside it.
    void GameContext::setConnection(const std::string& argClientId) {
        {
            std::lock_guard lock(memberMutex);
            setConnectionLocked(argClientId);
        }
        notifyChange();
    }

    // Records the connection, drops the voice turn and moves the revision; a lost
    // connection also drops the active turn. The caller holds memberMutex.
    void GameContext::setConnectionLocked(const std::string& argClientId) {
        memberClientId = argClientId;
        memberVoiceTurn = 0;
        if (argClientId.empty()) {
            // Invalidate first: no fenced work may pass isCurrent() or claim a
            // presentation once the connection is gone. memberHighestTurn is kept, so
            // late controls for older turns still cannot start them.
            memberConnected.store(false);
            memberActiveTurn.store(0);
            memberRevision.fetch_add(1);
            memberReason = "disconnected";
            return;
        }
        memberReason = memberConnectedBefore ? "reconnect" : "start";
        memberConnectedBefore = true;
        memberRevision.fetch_add(1);
        memberConnected.store(true);
    }

    // Copies every field under the mutex so the parts agree with each other.
    ContextSnapshot GameContext::snapshot() const {
        std::lock_guard lock(memberMutex);
        ContextSnapshot snap;
        snap.instanceId = memberInstanceId;
        snap.clientId = memberClientId;
        snap.revision = memberRevision.load();
        snap.loadGeneration = memberLoadGeneration;
        snap.ready = memberReady.load();
        snap.reason = memberReason;
        return snap;
    }

    // Makes this turn the single active turn if it is newer than any turn seen; older or repeated revisions are refused.
    bool GameContext::beginTurn(std::uint64_t argTurnRevision, std::uint64_t argExpectedContext) {
        std::lock_guard lock(memberMutex);
        if (argExpectedContext != 0 && (!memberConnected || !memberReady || memberRevision != argExpectedContext)) {
            return false;
        }
        if (argTurnRevision == 0 || argTurnRevision <= memberHighestTurn) {
            return false;
        }
        memberHighestTurn = argTurnRevision;
        memberActiveTurn.store(argTurnRevision);
        // A newer turn replaces any reply still being spoken.
        memberVoiceTurn = 0;
        return true;
    }

    // Cancels this turn and anything older: raises the highest seen revision and
    // clears an active or voice turn at or below it. A player cancellation is
    // recorded under the same lock, so no reader sees the invalidation without it.
    // Turn revisions only grow, so a late cancel of an older turn keeps a newer
    // turn's record; that older turn then ends as context_changed.
    void GameContext::cancelTurn(std::uint64_t argTurnRevision, bool argByPlayer) {
        std::lock_guard lock(memberMutex);
        if (argByPlayer && argTurnRevision != 0 && argTurnRevision >= memberPlayerCancelTurn) {
            memberPlayerCancelContext = memberRevision.load();
            memberPlayerCancelTurn = argTurnRevision;
        }
        memberHighestTurn = (std::max)(memberHighestTurn, argTurnRevision);
        const auto active = memberActiveTurn.load();
        if (active != 0 && active <= argTurnRevision) {
            memberActiveTurn.store(0);
        }
        if (memberVoiceTurn != 0 && memberVoiceTurn <= argTurnRevision) {
            memberVoiceTurn = 0;
        }
    }

    // True when the player cancelled exactly this turn in this still-current context.
    // The record keeps the revision it was made in, so a real context change wins.
    bool GameContext::playerCancelled(std::uint64_t argContextRevision, std::uint64_t argTurnRevision) const {
        std::lock_guard lock(memberMutex);
        return memberConnected.load() && memberReady.load() && memberRevision.load() == argContextRevision && argTurnRevision != 0 &&
            memberPlayerCancelContext == argContextRevision && memberPlayerCancelTurn == argTurnRevision;
    }

    // Classifies a turn as active, superseded by a newer turn, or cancelled.
    TurnState GameContext::turnState(std::uint64_t argTurnRevision) const {
        std::lock_guard lock(memberMutex);
        if (argTurnRevision != 0 && memberActiveTurn.load() == argTurnRevision) {
            return TurnState::ACTIVE;
        }
        return memberHighestTurn > argTurnRevision ? TurnState::SUPERSEDED : TurnState::CANCELLED;
    }

    // One-time claim of the right to show a reply. It succeeds only for the active turn in an
    // unchanged, connected and ready context, and clears the active turn so no second claim succeeds.
    GameContext::Claim GameContext::claimPresentation(std::uint64_t argContextRevision, std::uint64_t argTurnRevision) {
        std::lock_guard lock(memberMutex);
        if (!memberConnected.load() || !memberReady.load() || memberRevision.load() != argContextRevision) {
            return Claim::CONTEXT_CHANGED;
        }
        if (argTurnRevision == 0 || memberActiveTurn.load() != argTurnRevision) {
            return memberHighestTurn > argTurnRevision ? Claim::SUPERSEDED : Claim::CANCELLED;
        }
        memberActiveTurn.store(0);
        return Claim::CLAIMED;
    }

    // The same one-time claim, which also makes the turn the voice turn until its
    // playback ends (endVoice), the context changes, or cancelTurn or a newer
    // beginTurn invalidates it.
    GameContext::Claim GameContext::claimVoicedPresentation(std::uint64_t argContextRevision, std::uint64_t argTurnRevision, bool argContinuation) {
        std::lock_guard lock(memberMutex);
        if (!memberConnected.load() || !memberReady.load() || memberRevision.load() != argContextRevision) {
            return Claim::CONTEXT_CHANGED;
        }
        // Only the sequence coordinator may request a continuation after its per-line deduplication.
        if (argContinuation) {
            return argTurnRevision != 0 && memberVoiceTurn == argTurnRevision ? Claim::CLAIMED : Claim::CANCELLED;
        }
        if (argTurnRevision == 0 || memberActiveTurn.load() != argTurnRevision) {
            return memberHighestTurn > argTurnRevision ? Claim::SUPERSEDED : Claim::CANCELLED;
        }
        memberActiveTurn.store(0);
        memberVoiceTurn = argTurnRevision;
        return Claim::CLAIMED;
    }

    // True while a voiced reply may keep playing: same revision, connected, ready and still the voice turn.
    bool GameContext::voiceCurrent(std::uint64_t argContextRevision, std::uint64_t argTurnRevision) const {
        std::lock_guard lock(memberMutex);
        return memberConnected.load() && memberReady.load() && memberRevision.load() == argContextRevision && argTurnRevision != 0 && memberVoiceTurn == argTurnRevision;
    }

    // Clears the voice turn only if it is still this turn, so a late end never clears a newer voice.
    void GameContext::endVoice(std::uint64_t argTurnRevision) {
        std::lock_guard lock(memberMutex);
        if (memberVoiceTurn == argTurnRevision) {
            memberVoiceTurn = 0;
        }
    }

    // Stores the settings; start() launches the worker.
    ContextPublisher::ContextPublisher(std::string argApiBase, Log& argLog, GameContext& argContext) :
        memberApiBase(std::move(argApiBase)),
        memberLog(argLog),
        memberContext(argContext) {}

    // Stops and joins the worker so it never outlives the context it reads.
    ContextPublisher::~ContextPublisher() {
        stop();
    }

    // Starts the worker once. A thread creation failure is logged and returns false, leaving publishing off.
    bool ContextPublisher::start() {
        if (memberWorker.joinable()) {
            return true;
        }
        memberStopping = false;
        try {
            // The thread entry stops any exception, so it cannot end the process.
            memberWorker = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    memberLog.writeFailure("context_worker_aborted", {}, {}, std::current_exception());
                }
            });
        } catch (const std::system_error& e) {
            memberLog.write("context_publisher_start_failed", "code=" + std::to_string(e.code().value()));
            return false;
        }
        memberLog.write("context_publisher_started", "game_instance_id=" + memberContext.instanceId());
        return true;
    }

    // Sets the stop flag under the wait mutex, wakes the worker and joins it.
    void ContextPublisher::stop() {
        if (!memberWorker.joinable()) {
            return;
        }
        {
            std::lock_guard lock(memberWaitMutex);
            memberStopping = true;
        }
        memberWakeCv.notify_all();
        memberWorker.join();
        memberLog.write("context_publisher_stopped");
    }

    // Asks the worker to publish now instead of at the next poll.
    void ContextPublisher::wake() {
        {
            std::lock_guard lock(memberWaitMutex);
            memberWoken = true;
        }
        memberWakeCv.notify_all();
    }

    // Polls the local context and posts each new revision once it differs
    // from the last one the server accepted (or finally refused). Transport
    // errors, invalid acknowledgements and 502/503/504 retry the newest revision with capped backoff.
    void ContextPublisher::run() {
        std::uint64_t published = 0;
        auto          retryDelay = PUBLISH_RETRY_INITIAL;
        bool          failing = false;
        unsigned      failures = 0;  // consecutive; only the first and every 16th are logged
        while (!memberStopping) {
            {
                std::unique_lock lock(memberWaitMutex);
                memberWakeCv.wait_for(lock, failing ? retryDelay : PUBLISH_POLL, [this]() { return memberStopping.load() || memberWoken; });
                memberWoken = false;
            }
            if (memberStopping) {
                break;
            }
            const auto snap = memberContext.snapshot();
            if (snap.clientId.empty() || snap.revision == published) {
                failing = false;
                continue;
            }
            const nlohmann::json body = {
                { "game_instance_id", snap.instanceId },
                { "client_id", snap.clientId },
                { "context_revision", snap.revision },
                { "load_generation", snap.loadGeneration },
                { "state", snap.ready ? "ready" : "not_ready" },
                { "reason", snap.reason },
            };
            const std::string fields = "context_revision=" + std::to_string(snap.revision) + " state=" + (snap.ready ? "ready" : "not_ready") +
                                       " reason=" + snap.reason + " load_generation=" + std::to_string(snap.loadGeneration);
            try {
                auto       client = makeApiClient(memberApiBase, PUBLISH_MAX_TIMEOUT);
                const auto response = client.Post("/api/v1/game/context", dumpJson(body), "application/json");
                if (!response) {
                    if (++failures % 16 == 1) {
                        memberLog.write("context_publish_failed", fields + " error=" + httplib::to_string(response.error()) + " failures=" + std::to_string(failures));
                    }
                } else if (response->status == 200) {
                    bool duplicate = false;
                    std::uint64_t staled = 0;
                    if (!acknowledge(snap, response->body, duplicate, staled)) {
                        if (++failures % 16 == 1) {
                            memberLog.write("context_publish_failed", fields + " error=invalid_ack failures=" + std::to_string(failures));
                        }
                    } else if (memberStopping || memberContext.revision() != snap.revision) {
                        // A late accepted response cannot publish or register work for an older local context.
                        failing = false;
                        failures = 0;
                        retryDelay = PUBLISH_RETRY_INITIAL;
                        continue;
                    } else {
                        memberLog.write("context_published", fields + (duplicate ? " duplicate=1" : " duplicate=0") + " staled_turns=" + std::to_string(staled));
                        published = snap.revision;
                        failing = false;
                        failures = 0;
                        retryDelay = PUBLISH_RETRY_INITIAL;
                        notifyPublished(snap);
                        continue;
                    }
                } else if (!transientStatus(response->status)) {
                    // Permanent refusal (for example a newer revision is stored): do not loop on it.
                    memberLog.write("context_publish_refused", fields + " http_status=" + std::to_string(response->status));
                    published = snap.revision;
                    failing = false;
                    failures = 0;
                    continue;
                } else if (++failures % 16 == 1) {
                    memberLog.write("context_publish_failed", fields + " http_status=" + std::to_string(response->status) + " failures=" + std::to_string(failures));
                }
            } catch (...) {
                // Any exception, standard or not, counts as a failed attempt and is retried.
                // The count is formatted without allocating, so this handler cannot throw.
                if (++failures % 16 == 1) {
                    char       count[24] = " failures=";
                    const auto end = std::to_chars(count + 10, count + sizeof(count), failures).ptr;
                    memberLog.writeFailure("context_publish_failed", fields, std::string_view(count, static_cast<std::size_t>(end - count)), std::current_exception());
                }
            }
            retryDelay = failing ? (std::min)(retryDelay * 2, PUBLISH_RETRY_MAX) : PUBLISH_RETRY_INITIAL;
            failing = true;
        }
    }

    // The paired updateContext response has four root fields and the complete chim.context/1 view.
    // Validate both ready and not_ready replies even when no dependent listener is installed.
    bool ContextPublisher::acknowledge(const ContextSnapshot& argSnapshot, const std::string& argBody, bool& argDuplicate, std::uint64_t& argStaled) {
        const auto ack = parseBoundedJson(argBody);
        if (!ack.is_object() || ack.size() != 4 || !ack.contains("applied") || !ack["applied"].is_boolean()
            || !ack.contains("duplicate") || !ack["duplicate"].is_boolean()
            || ack["applied"] == ack["duplicate"] || !ack.contains("staled_turns") || !ack["staled_turns"].is_number_unsigned()
            || !ack.contains("context") || !ack["context"].is_object()) {
            return false;
        }
        const auto& echo = ack["context"];
        for (const auto* key : {"schema", "game_instance_id", "client_id", "context_revision", "load_generation", "state", "reason", "turn_revision", "active_turn_id", "updated_at"}) {
            if (!echo.contains(key)) { return false; }
        }
        if (echo.size() != 10 || echo["schema"] != "chim.context/1" || echo["game_instance_id"] != argSnapshot.instanceId
            || echo["client_id"] != argSnapshot.clientId || !echo["context_revision"].is_number_unsigned()
            || echo["context_revision"] != argSnapshot.revision || !echo["load_generation"].is_number_unsigned()
            || echo["load_generation"] != argSnapshot.loadGeneration || echo["state"] != (argSnapshot.ready ? "ready" : "not_ready")
            || echo["reason"] != argSnapshot.reason || !echo["turn_revision"].is_number_unsigned()
            || echo["turn_revision"].get<std::uint64_t>() > 9007199254740991ULL || !echo["updated_at"].is_string()) {
            return false;
        }
        const auto& updated = echo["updated_at"].get_ref<const std::string&>();
        if (updated.empty() || updated.size() > 64 || std::any_of(updated.begin(), updated.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; })) {
            return false;
        }
        if (!echo["active_turn_id"].is_null()) {
            if (!echo["active_turn_id"].is_string()) { return false; }
            const auto& turn = echo["active_turn_id"].get_ref<const std::string&>();
            if (turn.empty() || turn.size() > 64 || !std::all_of(turn.begin(), turn.end(), [](unsigned char c) {
                return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
            })) { return false; }
        }
        argDuplicate = ack["duplicate"].get<bool>();
        argStaled = ack["staled_turns"].get<std::uint64_t>();
        return !argDuplicate || argStaled == 0;
    }

    // A listener failure is logged without repeating an already accepted context or callback.
    void ContextPublisher::notifyPublished(const ContextSnapshot& argSnapshot) {
        if (!memberPublishedListener || !argSnapshot.ready || !memberContext.isCurrent(argSnapshot.revision)) {
            return;
        }
        try {
            memberPublishedListener(argSnapshot);
        } catch (...) {
            memberLog.writeFailure("context_listener_failed", "context_revision=", std::to_string(argSnapshot.revision), std::current_exception());
        }
    }
}
