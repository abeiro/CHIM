// Save/load control decisions. See SaveSync.h. The answer shapes follow the paired server's
// SaveStateManager (POST answers carry an outcome; the receipt nested in GET save/state does not)
// and api/v1/save/{created,loaded,state}.php (200, 400, 409 rejected, 503).

#include "features/saves/SaveSync.h"

#include "core/Uuid.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <limits>

namespace chim {
    namespace {
        // A JSON integer of at least argMinimum that fits std::int64_t; a larger unsigned number is
        // rejected instead of wrapping to a negative value.
        bool isInteger(const nlohmann::json& argObject, const char* argKey, std::int64_t argMinimum) {
            const auto found = argObject.find(argKey);
            if (found == argObject.end() || !found->is_number_integer()) {
                return false;
            }
            if (found->is_number_unsigned() && found->get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                return false;
            }
            return found->get<std::int64_t>() >= argMinimum;
        }

        // A JSON string, or null when argNullable.
        bool isText(const nlohmann::json& argObject, const char* argKey, bool argNullable) {
            const auto found = argObject.find(argKey);
            return found != argObject.end() && (found->is_string() || (argNullable && found->is_null()));
        }

        // True when argKey holds exactly the string argExpected. Never throws on another JSON type.
        bool isTextEqual(const nlohmann::json& argObject, const char* argKey, const std::string& argExpected) {
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_string() && found->get_ref<const std::string&>() == argExpected;
        }

        // A lowercase 8-4-4-4-12 hexadecimal UUID, the form the dialogue request carries.
        bool isCanonicalUuid(const std::string& argText) {
            if (argText.size() != 36) {
                return false;
            }
            for (std::size_t i = 0; i < argText.size(); ++i) {
                const char c = argText[i];
                const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
                if (dash ? c != '-' : !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
                    return false;
                }
            }
            return true;
        }

        // The reason of a 409 save.rejected, for the log and the diagnostic.
        std::string rejectionReason(const nlohmann::json& argBody) {
            return argBody.is_object() && isTextEqual(argBody, "type", "save.rejected") && isText(argBody, "reason", false)
                ? argBody["reason"].get<std::string>()
                : std::string("unknown");
        }
    }

    SaveSync::Actions SaveSync::invalidate(std::uint64_t argEpoch, Clock::time_point argNow) {
        // An operation already out keeps its record so its result can still be read back, but it
        // can never be sent again; one never sent is simply forgotten.
        Actions actions;
        epoch = argEpoch;
        revoke(actions);
        if (!pending.empty()) {
            spdlog::warn("save_sync_saves_dropped count={} reason=game_replaced", pending.size());
            pending.clear();
        }
        intent.reset();
        handoffControl.reset();
        fence.reset();
        dialogueOriginSupported = false;
        dialogueOriginRefused = false;
        activationOperationId.clear();
        suspended = false;
        checkActivation = false;
        // A new load gets the whole activation check budget; only this boundary and a restored check reset it.
        activationCheckAttempts = 0;
        continuationDone = false;
        lastSavedGamets = -1;
        due = {};
        if (submitted) {
            // A new load is the recovery event: the replaced record gets a fresh read-only budget.
            submitted->superseded = true;
            submitted->reconcileAttempts = 0;
            const bool attemptOut = inFlight && inFlight->kind == RequestKind::POST;
            if (!submitted->everSent && !attemptOut) {
                spdlog::info("save_sync_operation_abandoned operation_id={} reason=never_sent", submitted->operationId);
                submitted.reset();
            }
        }
        currentPhase = Phase::IDLE;
        next(actions, argNow);
        return actions;
    }

    SaveSync::Actions SaveSync::activate(std::uint64_t argEpoch, bool argNewGame, const std::string& argPlaythroughId, std::int64_t argGamets,
        const std::string& argClientLoadId, Clock::time_point argNow) {
        // A replaced operation still being checked goes first; next() then builds this activation.
        Actions actions;
        if (argEpoch != epoch) {
            spdlog::warn("save_sync_activation_ignored reason=stale_epoch epoch={} current={}", argEpoch, epoch);
            return actions;
        }
        intent = Intent{argEpoch, argNewGame, argPlaythroughId, argGamets, argClientLoadId, 0};
        handoffControl.reset();
        currentPhase = Phase::AWAIT_STATE;
        due = {};
        spdlog::info("save_sync_activation_pending epoch={} kind={} playthrough_id={} client_load_id={} gamets={}", argEpoch,
            argNewGame ? "created" : "loaded", argPlaythroughId, argClientLoadId, argGamets);
        next(actions, argNow);
        return actions;
    }

    SaveSync::Actions SaveSync::addSave(std::uint64_t argEpoch, const std::string& argPlaythroughId, std::int64_t argGamets, Clock::time_point argNow) {
        // Saves of one game reach the server in game order, one at a time, after its activation.
        Actions actions;
        if (currentPhase == Phase::BLOCKED) {
            spdlog::warn("save_sync_save_unsynchronized gamets={} reason=blocked", argGamets);
            return actions;
        }
        if (argEpoch != epoch || currentPhase == Phase::IDLE) {
            spdlog::warn("save_sync_save_dropped gamets={} reason=no_current_load", argGamets);
            return actions;
        }
        if (argGamets < lastSavedGamets) {
            block("save_time_went_back", actions);
            return actions;
        }
        if (pending.size() >= MAX_PENDING_SAVES) {
            block("save_queue_full", actions);
            return actions;
        }
        lastSavedGamets = argGamets;
        pending.push_back({argPlaythroughId, argGamets});
        next(actions, argNow);
        return actions;
    }

    SaveSync::Actions SaveSync::onAnswer(std::uint64_t argRequestId, const SaveSyncAnswer& argAnswer, Clock::time_point argNow) {
        // Answers come back one at a time; an unknown id was already given up on.
        Actions actions;
        if (!inFlight || inFlight->id != argRequestId) {
            spdlog::warn("save_sync_answer_ignored request={}", argRequestId);
            return actions;
        }
        const auto request = *inFlight;
        inFlight.reset();
        switch (request.kind) {
            case RequestKind::STATE:
                // The state read before an activation. A read for a replaced game is not used: the
                // newest game reads its own.
                if (argAnswer.withdrawn || !intent || request.epoch != epoch || intent->epoch != epoch) {
                    break;
                }
                if (argAnswer.status == 200 && isStateAnswer(argAnswer.body, false)) {
                    mintActivation(*intent, ControlRead{argAnswer.body["control"], hasDialogueOrigin(argAnswer.body)});
                    intent.reset();
                    currentPhase = Phase::AWAIT_COMMIT;
                } else if (argAnswer.status == 400 || argAnswer.status == 404 || argAnswer.status == 405 ||
                           (argAnswer.status == 200 && argAnswer.body.is_object())) {
                    block("unsupported_server_state status=" + std::to_string(argAnswer.status), actions);
                } else {
                    delay(intent->stateAttempts, argNow);
                }
                break;
            case RequestKind::POST:
                onPostAnswer(argAnswer, actions, argNow);
                break;
            case RequestKind::RECONCILE:
                onReconcileAnswer(argAnswer, actions, argNow);
                break;
            case RequestKind::ACTIVATION_CHECK:
                // A check of a replaced game says nothing about the newest one: it neither blocks
                // nor confirms it.
                if (request.epoch != epoch) {
                    spdlog::info("save_sync_activation_check_ignored reason=stale_epoch epoch={} current={}", request.epoch, epoch);
                    break;
                }
                onActivationCheckAnswer(argAnswer, actions, argNow);
                break;
        }
        next(actions, argNow);
        return actions;
    }

    SaveSync::Actions SaveSync::onQueueRefused(std::uint64_t argRequestId, Clock::time_point argNow) {
        // The attempt counts as used; nothing was sent, so a replaced operation can be forgotten.
        Actions actions;
        if (!inFlight || inFlight->id != argRequestId) {
            return actions;
        }
        const auto kind = inFlight->kind;
        inFlight.reset();
        spdlog::warn("save_sync_request_not_queued request={}", argRequestId);
        int attempts = 1;
        if (kind == RequestKind::STATE && intent) {
            attempts = intent->stateAttempts;
        } else if (kind == RequestKind::POST && submitted) {
            attempts = submitted->postAttempts;
        } else if (kind == RequestKind::RECONCILE && submitted) {
            attempts = submitted->reconcileAttempts;
        } else if (kind == RequestKind::ACTIVATION_CHECK) {
            attempts = activationCheckAttempts;
        }
        if (kind == RequestKind::POST && submitted && submitted->superseded && !submitted->everSent) {
            submitted.reset();
        }
        delay(attempts, argNow);
        next(actions, argNow);
        return actions;
    }

    SaveSync::Actions SaveSync::onAnswerLost(std::uint64_t argRequestId, Clock::time_point argNow) {
        // Nothing is known about the request: a POST may have committed, so it keeps an uncertain
        // record for read-only recovery. The current game blocks; a lost request of a replaced game
        // only hands over to the newest one, which reads that record first.
        Actions actions;
        if (!inFlight || inFlight->id != argRequestId) {
            spdlog::info("save_sync_lost_answer_ignored request={}", argRequestId);
            return actions;
        }
        const auto request = *inFlight;
        inFlight.reset();
        settleUnknown(request);
        if (request.epoch == epoch) {
            block("answer_delivery_lost request=" + std::to_string(argRequestId), actions);
            return actions;
        }
        spdlog::warn("save_sync_answer_lost_replaced_game request={} epoch={} current={}", argRequestId, request.epoch, epoch);
        next(actions, argNow);
        return actions;
    }

    SaveSync::Actions SaveSync::fail(const std::string& argReason) {
        // Called after an exception left a decision unfinished. A request still out is given up
        // (its late answer is ignored) and a POST among them is kept as uncertain for a new load.
        Actions actions;
        if (inFlight) {
            settleUnknown(*inFlight);
            inFlight.reset();
        }
        block("internal_error " + argReason, actions);
        return actions;
    }

    void SaveSync::settleUnknown(const InFlight& argRequest) {
        // Only a POST can have changed the server; a read-only check is simply asked again later.
        if (argRequest.kind == RequestKind::POST && submitted) {
            submitted->everSent = true;
            submitted->uncertain = true;
        }
    }

    SaveSync::Actions SaveSync::tick(Clock::time_point argNow) {
        // Only sends what is due; it never invents work.
        Actions actions;
        next(actions, argNow);
        return actions;
    }

    bool SaveSync::waitsForRetry() const {
        // A retry waits when nothing is out, synchronization still runs and its time is not reached.
        return !inFlight && currentPhase != Phase::BLOCKED && due != Clock::time_point{} &&
               (submitted || intent || checkActivation || (currentPhase == Phase::READY && !pending.empty()));
    }

    std::optional<ConfirmedLoadOrigin> SaveSync::confirmedOrigin(std::uint64_t argEpoch) const {
        // Each epoch commits at most one fence, assigned by its own activation and cleared when the
        // epoch ends, so a value keyed to the original epoch can never describe a newer load.
        if (argEpoch == 0 || argEpoch != epoch || currentPhase != Phase::READY || suspended || checkActivation || !fence || fence->epoch != argEpoch ||
            !dialogueOriginSupported || dialogueOriginRefused || fence->loadGeneration < 1 || !isCanonicalUuid(fence->playthroughId) ||
            !isCanonicalUuid(fence->clientLoadId)) {
            return std::nullopt;
        }
        return ConfirmedLoadOrigin{argEpoch, fence->playthroughId, fence->loadGeneration, fence->clientLoadId};
    }

    bool SaveSync::holdsOrigin(const ConfirmedLoadOrigin& argOrigin) const {
        // The full triple is compared, not only the epoch, so a refusal is applied to its own load only.
        return currentPhase != Phase::BLOCKED && argOrigin.localEpoch != 0 && argOrigin.localEpoch == epoch && fence && fence->epoch == epoch &&
               fence->playthroughId == argOrigin.playthroughId && fence->loadGeneration == argOrigin.loadGeneration &&
               fence->clientLoadId == argOrigin.clientLoadId;
    }

    SaveSync::Actions SaveSync::recheckActivation(Clock::time_point argNow) {
        // Reuses the suspension of an uncertain ordinary save: a save already submitted keeps its
        // priority and, once it succeeds, hands over to the activation check (succeed()); a check
        // already pending is joined as it is. Nothing here touches the attempt count or due time.
        Actions actions;
        if (currentPhase != Phase::READY || !fence) {
            spdlog::info("save_sync_origin_recheck_ignored phase={}", static_cast<int>(currentPhase));
            return actions;
        }
        const bool joined = suspended || checkActivation;
        revoke(actions);
        suspended = true;
        checkActivation = true;
        spdlog::warn("save_sync_origin_recheck epoch={} joined={} attempts_used={}", epoch, joined, activationCheckAttempts);
        next(actions, argNow);
        return actions;
    }

    void SaveSync::refuseOrigin() {
        // Readiness of the saves is unaffected; only the dialogue origin is withheld.
        if (!dialogueOriginRefused) {
            spdlog::warn("save_sync_origin_refused epoch={} reason=origin_required", epoch);
        }
        dialogueOriginRefused = true;
    }

    void SaveSync::next(Actions& argActions, Clock::time_point argNow) {
        // 1. A submitted operation is finished first: its receipt is read when its last attempt is
        //    uncertain or it was replaced after being sent; otherwise the identical POST is resent.
        // 2. The confirmed activation is checked again after an uncertain ordinary save.
        // 3. A waiting activation reads the control state (or uses the one read while checking a
        //    replaced operation), then posts once.
        // 4. Ordinary saves go one at a time while the game is confirmed.
        if (inFlight || currentPhase == Phase::BLOCKED || argNow < due) {
            return;
        }
        due = {};
        Request request;
        request.id = ++nextRequestId;
        RequestKind kind = RequestKind::STATE;
        if (submitted && (submitted->uncertain || (submitted->superseded && submitted->everSent))) {
            if (submitted->reconcileAttempts >= MAX_RECONCILE_ATTEMPTS) {
                block("receipt_check_exhausted operation_id=" + submitted->operationId, argActions);
                return;
            }
            ++submitted->reconcileAttempts;
            kind = RequestKind::RECONCILE;
            request.isGet = true;
            request.path = std::string(STATE_PATH) + "?operation_id=" + submitted->operationId;
        } else if (submitted && submitted->superseded) {
            spdlog::info("save_sync_operation_abandoned operation_id={} reason=never_sent", submitted->operationId);
            submitted.reset();
            next(argActions, argNow);
            return;
        } else if (submitted) {
            if (submitted->postAttempts >= MAX_POST_ATTEMPTS) {
                block("post_attempts_exhausted operation_id=" + submitted->operationId, argActions);
                return;
            }
            ++submitted->postAttempts;
            kind = RequestKind::POST;
            request.path = submitted->path;
            request.body = submitted->body;
            request.originEpoch = submitted->epoch;
        } else if (checkActivation) {
            if (activationCheckAttempts >= MAX_RECONCILE_ATTEMPTS) {
                block("activation_check_exhausted", argActions);
                return;
            }
            ++activationCheckAttempts;
            kind = RequestKind::ACTIVATION_CHECK;
            request.isGet = true;
            request.path = std::string(STATE_PATH) + "?operation_id=" + activationOperationId;
        } else if (intent && intent->epoch == epoch) {
            if (handoffControl) {
                mintActivation(*intent, *handoffControl);
                handoffControl.reset();
                intent.reset();
                currentPhase = Phase::AWAIT_COMMIT;
                next(argActions, argNow);
                return;
            }
            if (intent->stateAttempts >= MAX_STATE_ATTEMPTS) {
                block("state_read_exhausted", argActions);
                return;
            }
            ++intent->stateAttempts;
            kind = RequestKind::STATE;
            request.isGet = true;
            request.path = STATE_PATH;
            request.originEpoch = epoch;
        } else if (currentPhase == Phase::READY && !suspended && !pending.empty() && fence) {
            const auto save = pending.front();
            pending.pop_front();
            Operation operation;
            operation.epoch = epoch;
            operation.operationId = Uuid::random();
            operation.path = CREATED_PATH;
            operation.answerType = "save.recorded";
            operation.playthroughId = fence->playthroughId;
            operation.clientLoadId = fence->clientLoadId;
            operation.body = {{"type", "save.created"}, {"playthrough_id", save.playthroughId}, {"gamets", save.gamets},
                {"operation_id", operation.operationId}, {"client_load_id", fence->clientLoadId}, {"expected_control_revision", controlRevision},
                {"load_generation", fence->loadGeneration}};
            if (save.playthroughId != fence->playthroughId) {
                block("save_playthrough_changed", argActions);
                return;
            }
            submitted = std::move(operation);
            spdlog::info("save_sync_save_built operation_id={} gamets={} expected_control_revision={}", submitted->operationId, save.gamets, controlRevision);
            next(argActions, argNow);
            return;
        } else {
            return;
        }
        inFlight = InFlight{request.id, kind, epoch};
        argActions.send = std::move(request);
    }

    void SaveSync::mintActivation(const Intent& argIntent, const ControlRead& argControl) {
        // Built once from a fresh control state and never changed: a retry resends this exact body.
        // The capability of the same state answer travels with it until its receipt confirms it.
        Operation operation;
        operation.epoch = argIntent.epoch;
        operation.activation = true;
        operation.operationId = Uuid::random();
        operation.playthroughId = argIntent.playthroughId;
        operation.clientLoadId = argIntent.clientLoadId;
        operation.dialogueOrigin = argControl.dialogueOrigin;
        const auto revision = argControl.control["control_revision"].get<std::int64_t>();
        operation.body = {{"playthrough_id", argIntent.playthroughId}, {"gamets", argIntent.gamets}, {"operation_id", operation.operationId},
            {"client_load_id", argIntent.clientLoadId}, {"expected_control_revision", revision}};
        if (argIntent.newGame) {
            operation.path = CREATED_PATH;
            operation.answerType = "save.recorded";
            operation.body["type"] = "save.created";
            operation.body["starts_load"] = true;
        } else {
            operation.path = LOADED_PATH;
            operation.answerType = "save.restored";
            operation.body["type"] = "save.loaded";
        }
        spdlog::info("save_sync_activation_built operation_id={} expected_control_revision={}", operation.operationId, revision);
        submitted = std::move(operation);
    }

    void SaveSync::onPostAnswer(const SaveSyncAnswer& argAnswer, Actions& argActions, Clock::time_point argNow) {
        // Only a complete, matching accepted/duplicate answer confirms. Anything that may have
        // committed without a trusted answer is checked by reading its receipt, never by guessing.
        if (!submitted) {
            return;
        }
        auto& operation = *submitted;
        if (argAnswer.withdrawn) {
            if (operation.superseded && !operation.everSent) {
                spdlog::info("save_sync_operation_abandoned operation_id={} reason=withdrawn", operation.operationId);
                submitted.reset();
            } else {
                delay(operation.postAttempts, argNow);
            }
            return;
        }
        operation.everSent = true;
        const int status = argAnswer.status;
        const bool terminalRefusal = status == 400 || status == 404 || status == 405 || status == 409;
        if (operation.superseded) {
            if (terminalRefusal) {
                spdlog::info("save_sync_replaced_operation_refused operation_id={} status={} reason={}", operation.operationId, status,
                    rejectionReason(argAnswer.body));
                submitted.reset();
            } else {
                operation.uncertain = true;
            }
            return;
        }
        if (status == 409) {
            block("save_rejected reason=" + rejectionReason(argAnswer.body) + " operation_id=" + operation.operationId, argActions);
            return;
        }
        if (status == 400) {
            block("save_request_malformed operation_id=" + operation.operationId, argActions);
            return;
        }
        if (status == 404 || status == 405) {
            block("unsupported_server status=" + std::to_string(status), argActions);
            return;
        }
        if (status == 200 && argAnswer.body.is_object()) {
            const auto& body = argAnswer.body;
            const auto  outcome = body.value("outcome", nlohmann::json());
            if (!outcome.is_string()) {
                block("unsupported_server reason=answer_without_outcome", argActions);
                return;
            }
            if ((outcome != "accepted" && outcome != "duplicate") || !isReceipt(body, operation.operationId, operation.answerType)) {
                block("save_answer_invalid operation_id=" + operation.operationId, argActions);
                return;
            }
            succeed(body, argActions);
            return;
        }
        // No answer, a server failure (a 503 may come after the commit) or a body that is not JSON.
        operation.uncertain = true;
        if (!operation.activation && !suspended) {
            suspended = true;
            revoke(argActions);
            spdlog::warn("save_sync_ready_suspended operation_id={} status={}", operation.operationId, status);
        }
    }

    void SaveSync::onReconcileAnswer(const SaveSyncAnswer& argAnswer, Actions& argActions, Clock::time_point argNow) {
        // A receipt says what the server did with the operation. No receipt: a current operation is
        // resent unchanged; a replaced one is given up and never sent again.
        if (!submitted) {
            return;
        }
        auto& operation = *submitted;
        if (argAnswer.status == 400 || argAnswer.status == 404 || argAnswer.status == 405 ||
            (argAnswer.status == 200 && argAnswer.body.is_object() && !isStateAnswer(argAnswer.body, true))) {
            block("unsupported_server_state status=" + std::to_string(argAnswer.status), argActions);
            return;
        }
        if (argAnswer.withdrawn || argAnswer.status != 200 || !argAnswer.body.is_object()) {
            delay(operation.reconcileAttempts, argNow);
            return;
        }
        const auto& receipt = argAnswer.body["receipt"];
        const auto& control = argAnswer.body["control"];
        if (receipt.is_null()) {
            if (operation.superseded) {
                spdlog::info("save_sync_operation_abandoned operation_id={} reason=no_receipt", operation.operationId);
                submitted.reset();
                handoffControl = ControlRead{control, hasDialogueOrigin(argAnswer.body)};
                return;
            }
            operation.uncertain = false;
            delay(operation.postAttempts, argNow);
            return;
        }
        if (!isReceipt(receipt, operation.operationId, operation.answerType) || receipt["control"] != control) {
            block("receipt_invalid operation_id=" + operation.operationId, argActions);
            return;
        }
        if (operation.activation) {
            // The newest state answer read for this activation decides its capability.
            operation.dialogueOrigin = hasDialogueOrigin(argAnswer.body);
        }
        if (operation.superseded) {
            spdlog::info("save_sync_replaced_operation_recorded operation_id={} load_generation={} is_current={}", operation.operationId,
                receipt["load_generation"].dump(), receipt["is_current"].dump());
            submitted.reset();
            handoffControl = ControlRead{control, hasDialogueOrigin(argAnswer.body)};
            return;
        }
        succeed(receipt, argActions);
    }

    void SaveSync::onActivationCheckAnswer(const SaveSyncAnswer& argAnswer, Actions& argActions, Clock::time_point argNow) {
        // After an uncertain ordinary save, ready returns only when the original activation is
        // still the load the server follows. The same epoch is published again: no new load.
        // Blocked holds until a new load, so a late check answer cannot bring ready back.
        if (currentPhase == Phase::BLOCKED) {
            spdlog::info("save_sync_activation_check_while_blocked status={}", argAnswer.status);
            return;
        }
        if (argAnswer.status == 400 || argAnswer.status == 404 || argAnswer.status == 405 ||
            (argAnswer.status == 200 && argAnswer.body.is_object() && !isStateAnswer(argAnswer.body, true))) {
            block("unsupported_server_state status=" + std::to_string(argAnswer.status), argActions);
            return;
        }
        if (argAnswer.withdrawn || argAnswer.status != 200 || !argAnswer.body.is_object()) {
            delay(activationCheckAttempts, argNow);
            return;
        }
        const auto& receipt = argAnswer.body["receipt"];
        const auto& control = argAnswer.body["control"];
        if (receipt.is_null() || !isReceipt(receipt, activationOperationId, activationAnswerType) || receipt["control"] != control ||
            !receipt["is_current"].get<bool>() || !fence || receipt["playthrough_id"] != fence->playthroughId ||
            receipt["client_load_id"] != fence->clientLoadId || receipt["load_generation"] != fence->loadGeneration || !control["guarded_mode"].get<bool>() ||
            control["playthrough_id"] != fence->playthroughId || control["client_load_id"] != fence->clientLoadId ||
            control["load_generation"] != fence->loadGeneration) {
            block("activation_no_longer_current", argActions);
            return;
        }
        // The fence never changes here; only the capability is read again from this state answer.
        controlRevision = control["control_revision"].get<std::int64_t>();
        dialogueOriginSupported = hasDialogueOrigin(argAnswer.body);
        checkActivation = false;
        suspended = false;
        activationCheckAttempts = 0;
        spdlog::info("save_sync_ready_restored epoch={} control_revision={} dialogue_origin={}", epoch, controlRevision, dialogueOriginSupported);
        publish(argActions);
    }

    void SaveSync::succeed(const nlohmann::json& argReceipt, Actions& argActions) {
        // The receipt must be current and agree with the coherent control state it came with.
        auto&       operation = *submitted;
        if (currentPhase == Phase::BLOCKED) {
            // Blocked holds until a new load: the receipt is only recorded, nothing is published.
            spdlog::info("save_sync_receipt_while_blocked operation_id={} activation={} load_generation={}", operation.operationId,
                operation.activation, argReceipt["load_generation"].dump());
            submitted.reset();
            return;
        }
        const auto& control = argReceipt["control"];
        const bool  current = argReceipt["is_current"].get<bool>() && argReceipt["playthrough_id"] == operation.playthroughId &&
                             argReceipt["client_load_id"] == operation.clientLoadId;
        const bool  coherent = control["guarded_mode"].get<bool>() && control["playthrough_id"] == argReceipt["playthrough_id"] &&
                              control["client_load_id"] == argReceipt["client_load_id"] && control["load_generation"] == argReceipt["load_generation"] &&
                              control["control_revision"].get<std::int64_t>() >= argReceipt["control_revision"].get<std::int64_t>();
        if (!current || !coherent) {
            block("receipt_not_current operation_id=" + operation.operationId, argActions);
            return;
        }
        controlRevision = control["control_revision"].get<std::int64_t>();
        if (operation.activation) {
            fence = Fence{operation.epoch, argReceipt["playthrough_id"].get<std::string>(), argReceipt["client_load_id"].get<std::string>(),
                argReceipt["load_generation"].get<std::int64_t>()};
            dialogueOriginSupported = operation.dialogueOrigin;
            activationOperationId = operation.operationId;
            activationAnswerType = operation.answerType;
            submitted.reset();
            currentPhase = Phase::READY;
            spdlog::info("save_sync_ready epoch={} load_generation={} control_revision={} dialogue_origin={}", epoch, fence->loadGeneration, controlRevision,
                dialogueOriginSupported);
            publish(argActions);
            if (!continuationDone) {
                continuationDone = true;
                argActions.runContinuation = true;
            }
            return;
        }
        if (!fence || argReceipt["load_generation"] != fence->loadGeneration || argReceipt["client_load_id"] != fence->clientLoadId) {
            block("save_fence_mismatch operation_id=" + operation.operationId, argActions);
            return;
        }
        spdlog::info("save_sync_save_recorded operation_id={} control_revision={}", operation.operationId, controlRevision);
        const int usedReconcileAttempts = operation.reconcileAttempts;
        submitted.reset();
        if (suspended) {
            // One reconciliation budget: the activation check gets what the save's receipt reads left,
            // and never more than a check already owed (a stale_load recheck) had left.
            checkActivation = true;
            activationCheckAttempts = std::max(activationCheckAttempts, usedReconcileAttempts);
        }
    }

    void SaveSync::block(const std::string& argReason, Actions& argActions) {
        // A submitted operation keeps its record, so a later load can still read what happened to it.
        spdlog::error("save_sync_blocked reason={} dropped_saves={}", argReason, pending.size());
        currentPhase = Phase::BLOCKED;
        revoke(argActions);
        pending.clear();
        intent.reset();
        handoffControl.reset();
        checkActivation = false;
        due = {};
        argActions.diagnostic = "CHIM: saves are not synchronized with the server. Load a save to retry.";
    }

    void SaveSync::delay(int argAttempts, Clock::time_point argNow) {
        // 2 seconds before the second attempt, 4 before any later one.
        due = argNow + (argAttempts <= 1 ? std::chrono::duration_cast<Clock::duration>(FIRST_RETRY_DELAY)
                                         : std::chrono::duration_cast<Clock::duration>(LATER_RETRY_DELAY));
    }

    void SaveSync::publish(Actions& argActions) {
        // Readiness belongs to the epoch the confirmed activation was made for.
        argActions.publishReady = true;
        argActions.revokeReady = false;
        argActions.readyEpoch = epoch;
    }

    void SaveSync::revoke(Actions& argActions) {
        // Always reported, so a revoke never depends on what was published before.
        argActions.publishReady = false;
        argActions.revokeReady = true;
    }

    bool SaveSync::isControl(const nlohmann::json& argControl) {
        // control as PlaythroughDAO::readControl() returns it.
        return argControl.is_object() && isInteger(argControl, "control_revision", 0) && isInteger(argControl, "load_generation", 0) &&
               isText(argControl, "client_load_id", true) && isText(argControl, "playthrough_id", true) && argControl.contains("guarded_mode") &&
               argControl["guarded_mode"].is_boolean() && argControl.contains("last_order_gamets") &&
               (argControl["last_order_gamets"].is_null() || argControl["last_order_gamets"].is_number_integer());
    }

    bool SaveSync::isStateAnswer(const nlohmann::json& argBody, bool argWithReceipt) {
        // {"type":"save.state","control":{...}}, plus "receipt" (object or null) when an operation was asked.
        if (!argBody.is_object() || !isTextEqual(argBody, "type", "save.state") || !argBody.contains("control") || !isControl(argBody["control"])) {
            return false;
        }
        return !argWithReceipt || (argBody.contains("receipt") && (argBody["receipt"].is_null() || argBody["receipt"].is_object()));
    }

    bool SaveSync::hasDialogueOrigin(const nlohmann::json& argBody) {
        // Exactly the JSON integer 1: true, 1.0, "1", null, other versions and overflow all mean no.
        if (!argBody.is_object()) {
            return false;
        }
        const auto capabilities = argBody.find("capabilities");
        if (capabilities == argBody.end() || !capabilities->is_object()) {
            return false;
        }
        const auto version = capabilities->find("dialogue_origin");
        return version != capabilities->end() && version->is_number_integer() &&
               (version->is_number_unsigned() ? version->get<std::uint64_t>() == 1 : version->get<std::int64_t>() == 1);
    }

    bool SaveSync::isReceipt(const nlohmann::json& argReceipt, const std::string& argOperationId, const std::string& argAnswerType) {
        // Fence fields of SaveStateManager::fenceAnswer(); is_current and superseded must agree.
        return argReceipt.is_object() && isTextEqual(argReceipt, "type", argAnswerType) && isTextEqual(argReceipt, "operation_id", argOperationId) &&
               isText(argReceipt, "playthrough_id", false) && isText(argReceipt, "client_load_id", false) && isInteger(argReceipt, "load_generation", 1) &&
               isInteger(argReceipt, "control_revision", 1) && argReceipt.contains("is_current") && argReceipt["is_current"].is_boolean() &&
               argReceipt.contains("superseded") && argReceipt["superseded"].is_boolean() &&
               argReceipt["superseded"].get<bool>() == !argReceipt["is_current"].get<bool>() && argReceipt.contains("control") && isControl(argReceipt["control"]);
    }
}
