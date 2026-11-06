// NPC registration. See NpcRegistration.h.

#include "features/npcs/NpcRegistration.h"

#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "net/ApiClient.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <format>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace chim {
    namespace {
        // Returns a string field of argObject, or an empty string when it is missing or not text.
        std::string text(const nlohmann::json& argObject, const char* argKey) {
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        // An NPC waiting to be registered: until its name has stopped changing for [Npcs]
        // NameSettleSeconds (RealNames Extended renames generic NPCs a few seconds after they load),
        // and until it is within [Npcs] AddDistance.
        struct PendingActor {
            RE::ActorHandle                       handle;
            std::string                           name;
            std::chrono::steady_clock::time_point nameSince;
        };

        // Only touched on the game thread.
        std::vector<PendingActor> pendingActors;
        // Set by the worker when it queues periodicCheck and cleared by the task, so a stalled game
        // thread never gets a pile of them.
        std::atomic<bool> checkQueued = false;

        // The actor's display name as npc.add sends it.
        std::string displayName(RE::Actor* argActor) {
            const char* name = argActor->GetDisplayFullName();
            return name ? Text::limit(name, NpcRegistration::MAX_NAME_LENGTH) : std::string();
        }

        using OperationState = RegistrationOperation::State;
        using Transport = ClaimFinish::Transport;

        // The link pause lives in AgentRegistry (isLinkPaused), set by finishClaim in the same lock as the
        // claim match and reset by clear() and sendUnfinished: while set, only one probe claim per
        // LINK_PROBE_PASSES is made.
        // Game thread only: the last rid that got a claim, periodic passes paused since the last
        // probe, and the epoch whose missing origin was already logged.
        std::string   drainCursor;
        int           probePasses = 0;
        std::uint64_t heldLoggedEpoch = 0;

        // What one drain step did.
        enum class StepResult { NONE, CLAIMED, STOP };

        // Server value shapes (the patterns of the paired server 5d63d387).
        bool isUuid(const nlohmann::json& argValue) {
            if (!argValue.is_string()) {
                return false;
            }
            const auto& text = argValue.get_ref<const std::string&>();
            if (text.size() != 36) {
                return false;
            }
            for (std::size_t index = 0; index < text.size(); ++index) {
                const char character = text[index];
                const bool dash = index == 8 || index == 13 || index == 18 || index == 23;
                if (dash ? character != '-' : !((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f'))) {
                    return false;
                }
            }
            return true;
        }

        bool isUuidText(const std::string& argText) { return isUuid(nlohmann::json(argText)); }

        bool isRidText(const nlohmann::json& argValue) {
            if (!argValue.is_string() || argValue.get_ref<const std::string&>().size() != 8) {
                return false;
            }
            const auto& text = argValue.get_ref<const std::string&>();
            return std::all_of(text.begin(), text.end(), [](char argChar) { return (argChar >= '0' && argChar <= '9') || (argChar >= 'A' && argChar <= 'F'); });
        }

        // A JSON integer that fits std::int64_t.
        std::optional<std::int64_t> integer(const nlohmann::json& argValue) {
            if (argValue.is_number_unsigned()) {
                const auto value = argValue.get<std::uint64_t>();
                return value <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) ? std::optional<std::int64_t>(static_cast<std::int64_t>(value))
                                                                                                     : std::nullopt;
            }
            return argValue.is_number_integer() ? std::optional<std::int64_t>(argValue.get<std::int64_t>()) : std::nullopt;
        }

        // The member argKey of argObject, or null when it is missing.
        const nlohmann::json& member(const nlohmann::json& argObject, const char* argKey) {
            static const nlohmann::json missing;
            const auto found = argObject.find(argKey);
            return found == argObject.end() ? missing : *found;
        }

        bool isOptionalText(const nlohmann::json& argValue) { return argValue.is_null() || argValue.is_string(); }

        bool isExactInteger(const nlohmann::json& argValue, std::int64_t argExpected) {
            const auto value = integer(argValue);
            return value && *value == argExpected;
        }

        // True when argFence has exactly the three fence keys and names argOrigin.
        bool fenceMatches(const nlohmann::json& argFence, const ConfirmedLoadOrigin& argOrigin) {
            return argFence.is_object() && argFence.size() == 3 && isUuid(member(argFence, "playthrough_id")) &&
                   isUuid(member(argFence, "client_load_id")) && member(argFence, "playthrough_id") == argOrigin.playthroughId &&
                   member(argFence, "client_load_id") == argOrigin.clientLoadId && isExactInteger(member(argFence, "load_generation"), argOrigin.loadGeneration) &&
                   argOrigin.loadGeneration >= 1;
        }

        // A terminal answer the client settles locally, or from an answer it cannot trust.
        RegistrationAnswer unknownAnswer() {
            RegistrationAnswer answer;
            answer.state = OperationState::UNKNOWN;
            answer.agentState = Agent::State::REJECTED;
            answer.reason = "registration_unknown";
            return answer;
        }

        // The fields of one npc.add.result (WebSocket data, or a receipt's stored payload) with the
        // operation fields it is read with.
        struct ResultFields {
            std::string           status;
            std::string           outcome;
            std::string           reason;
            bool                  isCurrent = false;
            nlohmann::json        bindingId;
            nlohmann::json        assignmentId;
            nlohmann::json        assignmentRevision;
            const nlohmann::json* npc = nullptr;
        };

        // Validated activation of a result's npc object; empty when it was absent or malformed.
        void readActivation(const nlohmann::json& argNpc, RegistrationAnswer& argAnswer) {
            const auto& active = member(argNpc, "active");
            const auto& reason = member(argNpc, "activation_reason");
            if (active.is_boolean() && isOptionalText(reason)) {
                argAnswer.active = active.get<bool>();
                argAnswer.activationReason = reason.is_string() ? reason.get<std::string>() : std::string();
            }
        }

        // Maps one validated result to its terminal answer (the §3.1 table of the design). Empty when
        // the combination is not a terminal answer; argFailed is set for status and outcome failed.
        std::optional<RegistrationAnswer> mapResult(const ResultFields& argFields, bool& argFailed) {
            argFailed = false;
            const auto& npc = *argFields.npc;
            const bool  acceptedOrDuplicate = argFields.outcome == "accepted" || argFields.outcome == "duplicate";
            RegistrationAnswer answer;
            if (argFields.status == "failed" && argFields.outcome == "failed") {
                argFailed = true;
                return std::nullopt;
            }
            if (argFields.status == "managed" && acceptedOrDuplicate) {
                const auto characterId = integer(member(npc, "character_id"));
                if (!characterId || *characterId <= 0 || !member(npc, "active").is_boolean() || !isOptionalText(member(npc, "managed_by")) ||
                    !isOptionalText(member(npc, "activation_reason"))) {
                    return std::nullopt;
                }
                if (!argFields.isCurrent) {
                    answer.state = OperationState::STALE;
                    answer.agentState = Agent::State::REJECTED;
                    answer.reason = "stale_load";
                    return answer;
                }
                const auto revision = integer(argFields.assignmentRevision);
                if (!isUuid(argFields.bindingId) || !isUuid(argFields.assignmentId) || !revision || *revision < 1) {
                    auto unknown = unknownAnswer();
                    return unknown;
                }
                answer.state = OperationState::MANAGED;
                answer.agentState = Agent::State::MANAGED;
                answer.characterId = *characterId;
                answer.managedBy = text(npc, "managed_by");
                answer.bindingId = argFields.bindingId.get<std::string>();
                answer.assignmentId = argFields.assignmentId.get<std::string>();
                answer.assignmentRevision = *revision;
                readActivation(npc, answer);
                return answer;
            }
            if (argFields.status != "rejected") {
                return std::nullopt;
            }
            // Absent activation fields leave the stored activation unchanged; present ones must be valid
            // (design §3.1), else the whole result is malformed.
            const auto active = npc.find("active");
            if ((active != npc.end() && !active->is_boolean()) || !isOptionalText(member(npc, "activation_reason"))) {
                return std::nullopt;
            }
            if (argFields.outcome == "conflict") {
                answer.state = OperationState::CONFLICT;
                answer.agentState = Agent::State::REJECTED;
                answer.reason = "operation_conflict";
                return answer;
            }
            if (argFields.outcome == "stale" || (acceptedOrDuplicate && argFields.reason == "stale_load")) {
                answer.state = OperationState::STALE;
                answer.agentState = Agent::State::REJECTED;
                answer.reason = "stale_load";
                return answer;
            }
            if (!acceptedOrDuplicate) {
                return std::nullopt;
            }
            answer.state = OperationState::REJECTED;
            answer.agentState = Agent::State::REJECTED;
            answer.reason = argFields.reason;
            readActivation(npc, answer);
            return answer;
        }

        // Classifies a solicited receipt for argOperationId of argOrigin.
        ClaimFinish classifyReceipt(const ApiResponse& argResponse, const std::string& argOperationId, const ConfirmedLoadOrigin& argOrigin) {
            ClaimFinish finish;
            finish.connected = argResponse.connected;
            const auto settleUnknown = [&finish](const char* argWhy) {
                finish.transport = Transport::SETTLE;
                finish.answer = unknownAnswer();
                spdlog::warn("npc_receipt_unknown reason={}", argWhy);
            };
            if (argResponse.withdrawn) {
                finish.transport = Transport::WITHDRAWN;
                return finish;
            }
            if (argResponse.status == 404) {
                settleUnknown("receipt_unsupported");
                return finish;
            }
            if (argResponse.status == 400) {
                settleUnknown("receipt_bad_request");
                return finish;
            }
            if (argResponse.status != 200) {
                finish.transport = Transport::RECEIPT_RETRY;
                return finish;
            }
            const auto& body = argResponse.body;
            if (!body.is_object() || member(body, "type") != "npc.add.receipt" || !body.contains("receipt")) {
                settleUnknown("receipt_malformed");
                return finish;
            }
            const auto& receipt = body["receipt"];
            if (receipt.is_null()) {
                finish.transport = Transport::RECEIPT_EMPTY;
                return finish;
            }
            if (!receipt.is_object()) {
                settleUnknown("receipt_malformed");
                return finish;
            }
            const auto& bindingId = member(receipt, "binding_id");
            const auto& result = member(receipt, "result");
            if (member(receipt, "operation_id") != argOperationId || !fenceMatches(member(receipt, "fence"), argOrigin) ||
                !isExactInteger(member(receipt, "requested_protocol"), NpcRegistration::REGISTRATION_PROTOCOL) ||
                !isExactInteger(member(receipt, "registration_protocol"), NpcRegistration::REGISTRATION_PROTOCOL) ||
                !member(receipt, "is_current").is_boolean() || !(bindingId.is_null() || isUuid(bindingId)) || !result.is_object()) {
                settleUnknown("receipt_mismatch");
                return finish;
            }
            const auto& payload = member(result, "payload");
            if (!payload.is_object()) {
                if (result.size() == 2 && member(result, "status") == "rejected" && member(result, "reason") == "stale_load") {
                    finish.transport = Transport::SETTLE;
                    auto stale = unknownAnswer();
                    stale.state = OperationState::STALE;
                    stale.reason = "stale_load";
                    finish.answer = stale;
                    return finish;
                }
                settleUnknown("receipt_malformed");
                return finish;
            }
            const auto& npc = member(payload, "npc");
            if (member(payload, "type") != "npc.add.result" || !npc.is_object() || !isRidText(member(npc, "rid")) || !member(payload, "status").is_string() ||
                !isOptionalText(member(payload, "reason"))) {
                settleUnknown("receipt_malformed");
                return finish;
            }
            ResultFields fields;
            fields.status = member(payload, "status").get<std::string>();
            fields.outcome = "accepted";
            fields.reason = text(payload, "reason");
            fields.isCurrent = member(receipt, "is_current").get<bool>();
            fields.bindingId = bindingId;
            fields.assignmentId = member(result, "assignment_id");
            fields.assignmentRevision = member(result, "assignment_revision");
            fields.npc = &npc;
            bool failed = false;
            auto answer = mapResult(fields, failed);
            if (!answer) {
                settleUnknown("receipt_malformed");
                return finish;
            }
            finish.transport = Transport::SETTLE;
            finish.answer = std::move(answer);
            return finish;
        }

        // Classifies the HTTP answer of a POST. Only a 400 is certain before acceptance; any other
        // answer than 202 may have reached a running backend.
        ClaimFinish classifyPost(const ApiResponse& argResponse) {
            ClaimFinish finish;
            finish.connected = argResponse.connected;
            if (argResponse.withdrawn) {
                finish.transport = Transport::WITHDRAWN;
            } else if (argResponse.status == 202) {
                finish.transport = Transport::ACCEPTED_202;
            } else if (argResponse.status == 400) {
                RegistrationAnswer answer;
                answer.state = OperationState::REJECTED;
                answer.agentState = Agent::State::REJECTED;
                answer.reason = "bad_request";
                finish.transport = Transport::SETTLE;
                finish.answer = std::move(answer);
            } else {
                finish.transport = Transport::UNCERTAIN_ANSWER;
            }
            return finish;
        }

        // The player message for a requested operation that ended in argAnswer, from its frozen name.
        std::string noticeText(const std::string& argName, const RegistrationAnswer& argAnswer) {
            switch (argAnswer.state) {
                case OperationState::MANAGED:
                    return argAnswer.active.value_or(false) ? std::format("CHIM: {} is now AI-driven.", argName)
                                                             : std::format("CHIM: {} was not activated ({}).", argName, argAnswer.activationReason);
                case OperationState::REJECTED:
                    return std::format("CHIM: {} was not activated ({}).", argName, argAnswer.activationReason.empty() ? argAnswer.reason : argAnswer.activationReason);
                case OperationState::STALE:
                    return std::format("CHIM: {} was not activated: the game load changed.", argName);
                case OperationState::CONFLICT:
                    return std::format("CHIM: {} was not activated (internal registration conflict).", argName);
                default:
                    return std::format("CHIM: {}: activation result unknown; try again later.", argName);
            }
        }

        // Queues the notice of a requested operation that just settled. Shown on the game thread only
        // while the epoch, the same operation in the same terminal state, and no newer manual intent
        // still hold.
        void queueNotice(const std::string& argRid, const std::string& argOperationId, std::uint64_t argEpoch, const std::string& argName,
            const RegistrationAnswer& argAnswer) {
            const auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) {
                spdlog::warn("npc_notice_dropped rid={} operation_id={} reason=no_task_interface", argRid, argOperationId);
                return;
            }
            tasks->AddTask([rid = argRid, operationId = argOperationId, epoch = argEpoch, state = argAnswer.state, message = noticeText(argName, argAnswer)]() {
                const auto agent = AgentRegistry::get().find(rid);
                if (LoadEpoch::current() != epoch || !agent || !agent->registration || agent->registration->operationId != operationId ||
                    agent->registration->state != state || agent->deferredManual) {
                    spdlog::info("npc_notice_dropped rid={} operation_id={} reason=superseded", rid, operationId);
                    return;
                }
                RE::DebugNotification(message.c_str(), nullptr, false);
            });
        }

        // The one end of a claim callback: a single finishClaim (which also publishes the link pause of a
        // matched claim of the current epoch, under the registry lock), then the notice when this call
        // settled a requested operation.
        void completeClaim(const std::string& argRid, const RegistrationOperation& argClaim, const ClaimFinish& argFinish) {
            const auto result = AgentRegistry::get().finishClaim(argRid, argClaim.operationId, argClaim.claimToken, argFinish);
            if (!result.matched) {
                spdlog::info("npc_claim_unmatched rid={} operation_id={} token={}", argRid, argClaim.operationId, argClaim.claimToken);
                return;
            }
            if (result.settled && argFinish.answer) {
                spdlog::info("npc_registration_settled rid={} operation_id={} state={} reason={}", argRid, argClaim.operationId,
                    static_cast<int>(argFinish.answer->state), argFinish.answer->reason);
                if (argClaim.notifyPlayer) {
                    queueNotice(argRid, argClaim.operationId, argClaim.origin.localEpoch, argClaim.name, *argFinish.answer);
                }
            }
        }

        // Settles argOperation UNKNOWN locally on the game thread (attempts used up, or no way to send it).
        void settleLocally(const std::string& argRid, const RegistrationOperation& argOperation, const char* argWhy) {
            const auto answer = unknownAnswer();
            if (!AgentRegistry::get().settleRegistration(argRid, argOperation.operationId, argOperation.origin, answer)) {
                return;
            }
            spdlog::warn("npc_registration_unknown rid={} operation_id={} reason={}", argRid, argOperation.operationId, argWhy);
            if (argOperation.notifyPlayer) {
                queueNotice(argRid, argOperation.operationId, argOperation.origin.localEpoch, argOperation.name, answer);
            }
        }

        // Queues the claimed request of argClaim. A refusal by the queue undoes the claim (no callback
        // will run) and stops the pass, so a full or stopped queue costs one warning per pass.
        StepResult queueClaim(const std::string& argRid, const RegistrationOperation& argClaim) {
            auto& registry = AgentRegistry::get();
            bool  queued = false;
            if (argClaim.request == RegistrationOperation::Request::POST) {
                nlohmann::json body;
                try {
                    body = nlohmann::json::parse(argClaim.bodyText);
                } catch (const std::exception& argError) {
                    spdlog::error("npc_registration_reparse_failed rid={} operation_id={} error={}", argRid, argClaim.operationId, argError.what());
                    registry.refuseClaim(argRid, argClaim.operationId, argClaim.claimToken);
                    settleLocally(argRid, argClaim, "body_reparse_failed");
                    return StepResult::NONE;
                }
                queued = ApiClient::get().post(
                    NpcRegistration::ADD_PATH, std::move(body),
                    [rid = argRid, claim = argClaim](const ApiResponse& argResponse) {
                        // The finish stays outside the catch, so a throwing finish can never cause a second one.
                        ClaimFinish finish;
                        try {
                            finish = classifyPost(argResponse);
                        } catch (const std::exception& argError) {
                            spdlog::error("npc_add_answer_invalid rid={} error={}", rid, argError.what());
                            finish = ClaimFinish{Transport::UNCERTAIN_ANSWER, argResponse.connected, std::nullopt};
                        }
                        if (finish.transport == Transport::UNCERTAIN_ANSWER) {
                            spdlog::warn("npc_add_uncertain rid={} operation_id={} status={} error={}", rid, claim.operationId, argResponse.status, argResponse.error);
                        }
                        completeClaim(rid, claim, finish);
                    },
                    argClaim.origin.localEpoch);
            } else {
                queued = ApiClient::get().get(
                    std::string(NpcRegistration::RECEIPT_PATH) + argClaim.operationId,
                    [rid = argRid, claim = argClaim](const ApiResponse& argResponse) {
                        ClaimFinish finish;
                        try {
                            finish = classifyReceipt(argResponse, claim.operationId, claim.origin);
                        } catch (const std::exception& argError) {
                            spdlog::error("npc_receipt_answer_invalid rid={} error={}", rid, argError.what());
                            finish = ClaimFinish{Transport::RECEIPT_RETRY, argResponse.connected, std::nullopt};
                        }
                        completeClaim(rid, claim, finish);
                    },
                    argClaim.origin.localEpoch);
            }
            if (!queued) {
                registry.refuseClaim(argRid, argClaim.operationId, argClaim.claimToken);
                spdlog::warn("npc_registration_queue_refused rid={} operation_id={}", argRid, argClaim.operationId);
                return StepResult::STOP;
            }
            spdlog::info("npc_registration_queued rid={} operation_id={} request={} token={}", argRid, argClaim.operationId,
                argClaim.request == RegistrationOperation::Request::POST ? "post" : "receipt", argClaim.claimToken);
            return StepResult::CLAIMED;
        }

        // Claims and queues argKind for argOperation.
        StepResult claim(const std::string& argRid, const RegistrationOperation& argOperation, RegistrationOperation::Request argKind, bool argProbe) {
            auto refusal = AgentRegistry::ClaimRefusal::NONE;
            const auto claimed = AgentRegistry::get().claimRequest(argRid, argOperation.operationId, argKind, argProbe, &refusal);
            if (claimed) {
                return queueClaim(argRid, *claimed);
            }
            if (refusal == AgentRegistry::ClaimRefusal::TOKENS_EXHAUSTED) {
                settleLocally(argRid, argOperation, "claim_tokens_exhausted");
            }
            return refusal == AgentRegistry::ClaimRefusal::OUTSTANDING_FULL || refusal == AgentRegistry::ClaimRefusal::PROBE_BUSY ? StepResult::STOP
                                                                                                                                  : StepResult::NONE;
        }

        // True when the confirmed origin has the server's shape (E14).
        bool isValidOrigin(const ConfirmedLoadOrigin& argOrigin) {
            return isUuidText(argOrigin.playthroughId) && isUuidText(argOrigin.clientLoadId) && argOrigin.loadGeneration >= 1;
        }

        // A local mint refusal: ends the intent, and tells the player when it came from a manual activation.
        void refuseMint(const Agent& argCandidate, const char* argReason) {
            AgentRegistry::get().rejectMint(argCandidate.rid, argReason);
            spdlog::error("npc_registration_mint_refused rid={} reason={}", argCandidate.rid, argReason);
            if (argCandidate.deferredManual) {
                RE::DebugNotification(std::format("CHIM: {} could not be registered ({}).", argCandidate.name, argReason).c_str(), nullptr, false);
            }
        }

        // Mints one guarded operation for argCandidate (§2.3 of the design), then claims its POST. Holds
        // without an origin; sets argMintClosed once admission is full, before anything is built.
        StepResult mint(const Agent& argCandidate, bool argPredecessorUnsettled, bool argProbe, bool& argMintClosed) {
            auto&      registry = AgentRegistry::get();
            // Without a ready epoch or origin no mint of this pass can succeed, so the rest are skipped.
            const auto epoch = LoadEpoch::ready();
            if (epoch == 0) {
                argMintClosed = true;
                return StepResult::NONE;
            }
            const auto origin = SaveState::confirmedOrigin(epoch);
            if (!origin) {
                argMintClosed = true;
                if (heldLoggedEpoch != epoch) {
                    heldLoggedEpoch = epoch;
                    spdlog::info("npc_registration_held reason=no_confirmed_origin epoch={}", epoch);
                }
                return StepResult::NONE;
            }
            if (!registry.canAdmitRegistration()) {
                argMintClosed = true;
                return StepResult::NONE;
            }
            if (!isValidOrigin(*origin)) {
                refuseMint(argCandidate, "registration_origin_invalid");
                return StepResult::NONE;
            }
            const auto agent = registry.find(argCandidate.rid);
            if (!agent) {
                return StepResult::NONE;
            }

            RegistrationOperation operation;
            try {
                // plugin is omitted for FF (run-time) rids, which no plugin owns; the server keys them by rid.
                nlohmann::json npc = {{"rid", agent->rid}, {"base_rid", agent->baseRid}, {"name", agent->name}, {"gender", agent->gender},
                    {"playthrough_id", SaveState::playthroughId()}};
                if (!agent->plugin.empty()) {
                    npc["plugin"] = agent->plugin;
                }
                if (!agent->templateRid.empty() && !agent->templatePlugin.empty()) {
                    npc[NpcRegistration::TEMPLATE_RID_FIELD] = agent->templateRid;
                    npc[NpcRegistration::TEMPLATE_PLUGIN_FIELD] = agent->templatePlugin;
                }
                if (!agent->race.empty()) {
                    npc["race"] = agent->race;
                }
                if (!agent->className.empty()) {
                    npc["class"] = agent->className;
                }
                if (argCandidate.deferredManual || agent->activation == NpcRegistration::MANUAL_ACTIVATION) {
                    npc[NpcRegistration::ACTIVATION_FIELD] = NpcRegistration::MANUAL_ACTIVATION;
                }
                if (argCandidate.deferredRename && !agent->deferredPreviousName.empty()) {
                    npc[NpcRegistration::PREVIOUS_NAME_FIELD] = agent->deferredPreviousName;
                }
                if (!agent->voiceId.empty()) {
                    npc[NpcRegistration::VOICE_FIELD] = agent->voiceId;
                    npc[NpcRegistration::VOICE_TYPE_FIELD] = agent->voiceTypeRid;
                }
                // An NPC met during a load has no time yet; it is placed at the moment it is minted.
                const auto     gamets = agent->gamets > 0 ? agent->gamets : SaveState::currentGamets();
                operation.operationId = Uuid::random();
                const nlohmann::json body = {{"type", "npc.add"}, {"gamets", gamets}, {"operation_id", operation.operationId},
                    {"playthrough_id", origin->playthroughId}, {"load_generation", origin->loadGeneration}, {"client_load_id", origin->clientLoadId},
                    {"registration_protocol", NpcRegistration::REGISTRATION_PROTOCOL}, {"npc", std::move(npc)}};
                // The handler ApiClient uses, so invalid game text never throws here or when it is sent.
                operation.bodyText = body.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            } catch (const std::exception& argError) {
                spdlog::error("npc_registration_mint_failed rid={} error={}", argCandidate.rid, argError.what());
                refuseMint(argCandidate, "registration_mint_failed");
                return StepResult::NONE;
            }
            if (operation.bodyText.size() > NpcRegistration::MAX_BODY_BYTES) {
                refuseMint(argCandidate, "registration_body_too_large");
                return StepResult::NONE;
            }
            operation.origin = *origin;
            operation.name = agent->name;
            operation.notifyPlayer = argCandidate.deferredManual;
            const auto operationId = operation.operationId;
            if (!registry.beginRegistration(argCandidate.rid, std::move(operation), argPredecessorUnsettled)) {
                return StepResult::NONE;
            }
            spdlog::info("npc_registration_minted rid={} operation_id={} name={}", argCandidate.rid, operationId, agent->name);
            RegistrationOperation minted;
            minted.operationId = operationId;
            minted.origin = *origin;
            minted.name = agent->name;
            minted.notifyPlayer = argCandidate.deferredManual;
            return claim(argCandidate.rid, minted, RegistrationOperation::Request::POST, argProbe);
        }

        // One candidate of a drain pass. argAllowClaims is false while the link is paused (except for
        // the probe): local settles and intent drops still run, claims and mints do not.
        StepResult step(const Agent& argCandidate, bool argAllowClaims, bool argProbe, bool& argMintClosed) {
            const auto& operation = argCandidate.registration;
            if (!operation || (operation->isTerminal() && operation->request == RegistrationOperation::Request::NONE)) {
                bool predecessorUnsettled = false;
                if (operation) {
                    // §2.4: what a deferred intent does after its operation settled.
                    const auto state = operation->state;
                    const bool manual = argCandidate.deferredManual;
                    const char* drop = nullptr;
                    if (state == OperationState::REJECTED && !manual) {
                        drop = "predecessor_rejected";
                    } else if (state == OperationState::UNKNOWN && !manual) {
                        drop = "predecessor_unknown";
                    } else if (state == OperationState::STALE || state == OperationState::CONFLICT) {
                        drop = state == OperationState::STALE ? "predecessor_stale" : "predecessor_conflict";
                    }
                    if (drop) {
                        if (AgentRegistry::get().dropDeferredIntent(argCandidate.rid, operation->operationId)) {
                            spdlog::info("npc_registration_deferred_dropped rid={} reason={}", argCandidate.rid, drop);
                        }
                        return StepResult::NONE;
                    }
                    predecessorUnsettled = state == OperationState::UNKNOWN;
                }
                if (!argAllowClaims || argMintClosed) {
                    return StepResult::NONE;
                }
                return mint(argCandidate, predecessorUnsettled, argProbe, argMintClosed);
            }
            if (operation->isTerminal() || operation->request != RegistrationOperation::Request::NONE) {
                return StepResult::NONE;
            }
            if (operation->state == OperationState::PREPARED) {
                if (operation->postAttempts >= AgentRegistry::MAX_POST_ATTEMPTS) {
                    settleLocally(argCandidate.rid, *operation, "registration_attempts_exhausted");
                    return StepResult::NONE;
                }
                return argAllowClaims ? claim(argCandidate.rid, *operation, RegistrationOperation::Request::POST, argProbe) : StepResult::NONE;
            }
            if (operation->state != OperationState::AWAIT_RESULT && operation->state != OperationState::UNCERTAIN) {
                return StepResult::NONE;
            }
            if (operation->receiptReads >= AgentRegistry::MAX_RECEIPT_READS) {
                settleLocally(argCandidate.rid, *operation, "registration_receipt_exhausted");
                return StepResult::NONE;
            }
            const int grace = operation->state == OperationState::AWAIT_RESULT ? NpcRegistration::RESULT_GRACE_PASSES
                              : operation->receiptReads == 0                   ? NpcRegistration::UNCERTAIN_GRACE_PASSES
                                                                               : NpcRegistration::RECEIPT_RETRY_PASSES;
            if (!argAllowClaims || operation->waitPasses < grace) {
                return StepResult::NONE;
            }
            return claim(argCandidate.rid, *operation, RegistrationOperation::Request::RECEIPT, argProbe);
        }
    }

    void NpcRegistration::onActorLoaded(RE::Actor* argActor) {
        // Only actors the plugin would register wait; others (animals, the dead) and NPCs already
        // known this session are not remembered (checkRenames follows the known ones).
        const auto settle = Config::get().npcNameSettleSeconds;
        if (!argActor || (settle <= 0.0f && isWithinAddDistance(argActor))) {
            registerActor(argActor);
            return;
        }
        if (argActor->IsPlayerRef() || argActor->IsDead() || !isAllowedKind(argActor) ||
            AgentRegistry::get().find(ReferenceResolver::toRid(argActor->GetFormID()))) {
            return;
        }
        const auto handle = argActor->GetHandle();
        const auto known = std::find_if(pendingActors.begin(), pendingActors.end(), [&handle](const PendingActor& argPending) {
            return argPending.handle == handle;
        });
        if (known != pendingActors.end()) {
            return;
        }
        if (pendingActors.size() >= MAX_PENDING_ACTORS) {
            spdlog::warn("npc_wait_skipped reason=list_full rid={}", ReferenceResolver::toRid(argActor->GetFormID()));
            return;
        }
        pendingActors.push_back({handle, displayName(argActor), std::chrono::steady_clock::now()});
    }

    void NpcRegistration::registerActor(RE::Actor* argActor) {
        // AgentRegistry decides whether the NPC is new, so a second load of the same actor costs
        // only the field reads. A new NPC stays UNSENT; the next drain registers it once the server
        // confirmed the load and its origin is known.
        auto agent = readActor(argActor, false);
        if (agent && SaveState::isTimelineReady()) {
            agent->gamets = SaveState::currentGamets();
        }
        if (agent) {
            remember(*agent);
        }
    }

    void NpcRegistration::scanLoadedActors() {
        // highActorHandles lists the actors the game fully processes, those near the player.
        // Resolving a handle gives a counted pointer, which keeps the actor alive while it is read.
        auto* processLists = RE::ProcessLists::GetSingleton();
        if (!processLists) {
            spdlog::warn("npc_scan_skipped reason=no_process_lists");
            return;
        }
        for (auto& handle : processLists->highActorHandles) {
            if (const auto actor = handle.get()) {
                onActorLoaded(actor.get());
            }
        }
    }

    void NpcRegistration::startPeriodicCheck() {
        // The worker never touches the game: it only queues periodicCheck. It runs for the whole
        // process (detached), as SKSE never unloads plugins and joining during DLL unload is unsafe.
        std::thread([]() {
            while (true) {
                std::this_thread::sleep_for(PERIODIC_CHECK_INTERVAL);
                const auto* tasks = SKSE::GetTaskInterface();
                if (!tasks || checkQueued.exchange(true)) {
                    continue;
                }
                tasks->AddTask([]() {
                    periodicCheck();
                    checkQueued = false;
                });
            }
        }).detach();
    }

    void NpcRegistration::clearPending() {
        // Handles of the previous game must not be resolved in the next one, and the drain starts the
        // next game from its first rid.
        pendingActors.clear();
        drainCursor.clear();
        probePasses = 0;
    }

    bool NpcRegistration::isWithinAddDistance(RE::Actor* argActor) {
        // Squared distances avoid a square root per actor; 0 disables the limit.
        const auto  limit = Config::get().npcAddDistance;
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (!argActor || limit <= 0.0f || !player) {
            return true;
        }
        return player->GetPosition().GetSquaredDistance(argActor->GetPosition()) <= limit * limit;
    }

    void NpcRegistration::periodicCheck() {
        // Waiting actors first, so an NPC registered here is not also seen as renamed. The drain runs
        // last, so this tick's new agents and renames are registered in the same pass.
        registerSettled();
        checkRenames();
        drain(true);
    }

    void NpcRegistration::registerSettled() {
        // An actor that unloaded or died is dropped: a later load event brings it back if needed. A
        // new name restarts the wait. Resolving a handle gives a counted pointer, which keeps the
        // actor alive while it is read.
        const auto now = std::chrono::steady_clock::now();
        const auto settle = std::chrono::duration<float>(Config::get().npcNameSettleSeconds);
        // A plain loop, as an entry is updated in place (std::erase_if predicates must not modify).
        for (auto entry = pendingActors.begin(); entry != pendingActors.end();) {
            const auto actor = entry->handle.get();
            if (!actor || !actor->Is3DLoaded() || actor->IsDead()) {
                entry = pendingActors.erase(entry);
                continue;
            }
            auto name = displayName(actor.get());
            if (name != entry->name) {
                spdlog::info("npc_name_changed_before_registration rid={} old_name={} new_name={}", ReferenceResolver::toRid(actor->GetFormID()), entry->name,
                    name);
                entry->name = std::move(name);
                entry->nameSince = now;
                ++entry;
                continue;
            }
            if (now - entry->nameSince < settle || !isWithinAddDistance(actor.get())) {
                ++entry;
                continue;
            }
            registerActor(actor.get());
            entry = pendingActors.erase(entry);
        }
    }

    void NpcRegistration::checkRenames() {
        // Known NPCs near the player whose display name is no longer the registered one (a rename
        // after registration). A plugin actor keeps its rid, so its name is updated and a rename intent
        // is recorded; the drain sends it with previous_name once any open operation settled. A
        // run-time (FF) rid with another name may be a new actor reusing the FormID, so it goes through
        // registerActor, which replaces it.
        auto* processLists = RE::ProcessLists::GetSingleton();
        if (!processLists) {
            return;
        }
        auto& registry = AgentRegistry::get();
        for (auto& handle : processLists->highActorHandles) {
            const auto actor = handle.get();
            if (!actor || actor->IsPlayerRef() || actor->IsDead()) {
                continue;
            }
            const auto rid = ReferenceResolver::toRid(actor->GetFormID());
            const auto name = displayName(actor.get());
            if (name.empty()) {
                continue;
            }
            if (ReferenceResolver::isRuntimeForm(actor->GetFormID())) {
                const auto known = registry.find(rid);
                if (known && known->name != name) {
                    registerActor(actor.get());
                }
                continue;
            }
            const auto previous = registry.rename(rid, name);
            if (!previous) {
                continue;
            }
            spdlog::info("npc_renamed rid={} old_name={} new_name={}", rid, *previous, name);
            const auto agent = registry.find(rid);
            if (agent && SaveState::isTimelineReady() && (agent->state == Agent::State::SENT || agent->state == Agent::State::MANAGED)) {
                registry.deferIntent(rid, true, false);
            }
        }
    }

    void NpcRegistration::onResult(const nlohmann::json& argData) {
        // Socket thread. Validation is pure and changes nothing; the registry then compares the
        // operation ID, fence and epoch again under its lock. npc.rid is only a lookup key.
        const auto& npc = member(argData, "npc");
        const auto& operation = member(argData, "operation");
        if (!argData.is_object() || !npc.is_object() || !isRidText(member(npc, "rid")) || !operation.is_object()) {
            spdlog::warn("npc_result_ignored reason=malformed_or_unguarded");
            return;
        }
        const auto  rid = npc["rid"].get<std::string>();
        const auto& status = member(argData, "status");
        const auto& outcome = member(operation, "outcome");
        const auto& characterId = member(operation, "character_id");
        const auto& revision = member(operation, "assignment_revision");
        const bool  valid = status.is_string() && (status == "managed" || status == "rejected" || status == "failed") && isOptionalText(member(argData, "reason")) &&
                           isUuid(member(operation, "operation_id")) && outcome.is_string() &&
                           (outcome == "accepted" || outcome == "duplicate" || outcome == "stale" || outcome == "conflict" || outcome == "failed") &&
                           member(operation, "replayed").is_boolean() && member(operation, "is_current").is_boolean() &&
                           isExactInteger(member(operation, "requested_protocol"), REGISTRATION_PROTOCOL) &&
                           isExactInteger(member(operation, "registration_protocol"), REGISTRATION_PROTOCOL) &&
                           (member(operation, "binding_id").is_null() || isUuid(member(operation, "binding_id"))) &&
                           (member(operation, "assignment_id").is_null() || isUuid(member(operation, "assignment_id"))) &&
                           (revision.is_null() || (integer(revision) && *integer(revision) >= 1)) && (characterId.is_null() || integer(characterId));
        if (!valid) {
            spdlog::warn("npc_result_ignored rid={} reason=malformed_operation", rid);
            return;
        }
        const auto operationId = operation["operation_id"].get<std::string>();
        const auto agent = AgentRegistry::get().find(rid);
        if (!agent || !agent->registration || agent->registration->operationId != operationId ||
            !fenceMatches(member(operation, "fence"), agent->registration->origin)) {
            spdlog::info("npc_result_ignored rid={} operation_id={} reason=not_this_operation", rid, operationId);
            return;
        }
        const auto origin = agent->registration->origin;
        ResultFields fields;
        fields.status = status.get<std::string>();
        fields.outcome = outcome.get<std::string>();
        fields.reason = text(argData, "reason");
        fields.isCurrent = operation["is_current"].get<bool>();
        fields.bindingId = member(operation, "binding_id");
        fields.assignmentId = member(operation, "assignment_id");
        fields.assignmentRevision = revision;
        fields.npc = &npc;
        bool failed = false;
        const auto answer = mapResult(fields, failed);
        if (failed) {
            // An attempt was rolled back, but an earlier one may still commit: the receipt is read first.
            const bool marked = AgentRegistry::get().markUncertain(rid, operationId, origin);
            spdlog::warn("npc_registration_failed rid={} operation_id={} marked_uncertain={}", rid, operationId, marked);
            return;
        }
        if (!answer || (fields.status == "managed" && integer(characterId) != integer(member(npc, "character_id")))) {
            spdlog::warn("npc_result_ignored rid={} operation_id={} reason=inconsistent_answer", rid, operationId);
            return;
        }
        if (!AgentRegistry::get().settleRegistration(rid, operationId, origin, *answer)) {
            spdlog::info("npc_result_ignored rid={} operation_id={} reason=already_settled_or_old_load", rid, operationId);
            return;
        }
        if (answer->state == OperationState::MANAGED) {
            spdlog::info("npc_managed rid={} character_id={} created={} binding_id={}", rid, answer->characterId, member(npc, "created").is_boolean() && member(npc, "created").get<bool>(),
                answer->bindingId);
        } else {
            // received_plugin is what the DLL sent; reported_plugin is the manifest owner of the rid.
            spdlog::warn("npc_rejected rid={} state={} reason={} received_plugin={} reported_plugin={}", rid, static_cast<int>(answer->state), answer->reason,
                text(npc, "received_plugin"), text(npc, "reported_plugin"));
        }
        if (answer->active) {
            spdlog::info("npc_activation rid={} active={} reason={}", rid, *answer->active, answer->activationReason);
        }
        if (agent->registration->notifyPlayer) {
            queueNotice(rid, operationId, origin.localEpoch, agent->registration->name, *answer);
        }
    }

    void NpcRegistration::sendUnfinished() {
        // Reconnect and ready are evidence that the link is back. Operations whose result was lost
        // while disconnected read their receipt when due; nothing is resent blindly.
        AgentRegistry::get().resumeLink();
        drain(false);
    }

    void NpcRegistration::activateManually(RE::Actor* argActor) {
        // Any kind of actor may be activated by hand (the [Npcs] race policy only filters automatic
        // registration). A new operation is minted even for an NPC already registered: "manual" makes
        // the server activate it, also on a repeat. "activating" is shown only when an operation for
        // this request was actually admitted now.
        auto agent = readActor(argActor, true);
        if (!agent) {
            RE::DebugNotification("CHIM: this actor cannot be activated.", nullptr, false);
            return;
        }
        agent->activation = MANUAL_ACTIVATION;
        agent->gamets = SaveState::currentGamets();
        auto& registry = AgentRegistry::get();
        if (!remember(*agent)) {
            registry.setManualActivation(agent->rid);
        }
        const auto before = registry.find(agent->rid);
        const auto beforeId = before && before->registration ? before->registration->operationId : std::string();
        registry.deferIntent(agent->rid, false, true);
        if (!SaveState::isTimelineReady()) {
            RE::DebugNotification("CHIM is not connected to a game session yet.", nullptr, false);
            return;
        }
        drain(false);
        const auto after = registry.find(agent->rid);
        if (after && after->registration && after->registration->operationId != beforeId && after->registration->notifyPlayer) {
            RE::DebugNotification(std::format("CHIM: activating {}...", agent->name).c_str(), nullptr, false);
        } else if (!SaveState::confirmedOrigin(LoadEpoch::ready())) {
            RE::DebugNotification(SaveState::originProblem().c_str(), nullptr, false);
        }
    }

    std::optional<Agent> NpcRegistration::readActor(RE::Actor* argActor, bool argAnyKind) {
        // Only engine reads on the game thread. The owning plugin comes from the rid prefix, the same
        // rule the server uses; a plugin that only overrides the reference does not own it.
        if (!argActor || argActor->IsPlayerRef() || argActor->IsDead()) {
            return std::nullopt;
        }
        const auto formId = argActor->GetFormID();
        const bool runtime = ReferenceResolver::isRuntimeForm(formId);
        const auto* base = argActor->GetActorBase();
        const char* name = argActor->GetDisplayFullName();
        const auto plugin = runtime ? std::string() : ReferenceResolver::owningPlugin(formId);
        if (!base || (!runtime && plugin.empty()) || !name || !*name || (!argAnyKind && !isAllowedKind(argActor))) {
            return std::nullopt;
        }

        Agent agent;
        agent.rid = ReferenceResolver::toRid(formId);
        agent.baseRid = ReferenceResolver::toRid(base->GetFormID());
        agent.plugin = plugin;
        agent.name = Text::limit(name, MAX_NAME_LENGTH);
        if (const auto* race = argActor->GetRace()) {
            agent.race = Text::limit(race->GetFormEditorID(), MAX_DETAIL_LENGTH);
        }
        if (runtime) {
            // A spawned actor's base is often an FF copy built from a leveled list; its face NPC chain
            // ends at the plugin record it was made from. Sent for information only.
            const auto* root = base->GetRootFaceNPC();
            if (root && !ReferenceResolver::isRuntimeForm(root->GetFormID())) {
                agent.templateRid = ReferenceResolver::toRid(root->GetFormID());
                agent.templatePlugin = ReferenceResolver::owningPlugin(root->GetFormID());
            }
        }
        agent.gender = base->GetSex() == RE::SEX::kFemale ? "female" : "male";
        if (base->npcClass) {
            agent.className = Text::limit(base->npcClass->GetFullName(), MAX_DETAIL_LENGTH);
        }
        if (const auto* voice = base->voiceType) {
            // Lowercase editor ID, as the previous CHIM plugin sent it; the server uses it as the TTS voice.
            auto voiceName = Text::from(voice->GetFormEditorID());
            voiceName.erase(0, voiceName.find_first_not_of(" 	"));
            voiceName.erase(voiceName.find_last_not_of(" 	") + 1);
            std::transform(voiceName.begin(), voiceName.end(), voiceName.begin(), [](unsigned char argChar) { return static_cast<char>(std::tolower(argChar)); });
            agent.voiceId = Text::limit(voiceName, MAX_DETAIL_LENGTH);
            agent.voiceTypeRid = ReferenceResolver::toRid(voice->GetFormID());
        }
        return agent;
    }

    bool NpcRegistration::remember(const Agent& argAgent) {
        // Plugin actors keep their first sighting; only run-time FormIDs (rid "FF......", as toRid
        // writes it) are reused by the game.
        auto& registry = AgentRegistry::get();
        return argAgent.rid.starts_with("FF") ? registry.addOrReplaceReused(argAgent) : registry.add(argAgent);
    }

    bool NpcRegistration::isAllowedKind(RE::Actor* argActor) {
        // Policy from [Npcs] in chim.ini: any configured keyword (checked on the NPC record and its
        // race), or a configured race editor ID. The default, ActorTypeNPC, keeps humanoids only.
        const auto& config = Config::get();
        for (const auto& keyword : config.npcKeywords) {
            if (argActor->HasKeywordString(keyword)) {
                return true;
            }
        }
        const auto* race = argActor->GetRace();
        if (!race) {
            return false;
        }
        const std::string_view raceId = race->GetFormEditorID();
        for (const auto& allowed : config.npcRaces) {
            if (allowed.size() == raceId.size() && std::equal(allowed.begin(), allowed.end(), raceId.begin(), [](char argLeft, char argRight) {
                    return std::tolower(static_cast<unsigned char>(argLeft)) == std::tolower(static_cast<unsigned char>(argRight));
                })) {
                return true;
            }
        }
        return false;
    }

    void NpcRegistration::drain(bool argPeriodic) {
        // Game thread. Fair after the last claimed rid, at most MAX_REQUESTS_PER_PASS claims; a paused
        // link allows one probe claim per LINK_PROBE_PASSES periodic passes, charged to the probed
        // operation's own attempts. Local settles and intent drops run even while paused.
        if (!SaveState::isTimelineReady()) {
            return;
        }
        auto& registry = AgentRegistry::get();
        if (argPeriodic) {
            registry.ageWaitingRegistrations();
        }
        const bool paused = registry.isLinkPaused();
        bool       probe = false;
        if (!paused) {
            probePasses = 0;
        } else if (argPeriodic && ++probePasses >= LINK_PROBE_PASSES) {
            probe = true;
        }
        const auto candidates = registry.registrationCandidates();
        const auto first = std::upper_bound(candidates.begin(), candidates.end(), drainCursor,
            [](const std::string& argCursor, const Agent& argAgent) { return argCursor < argAgent.rid; });
        const auto start = static_cast<std::size_t>(std::distance(candidates.begin(), first));
        const bool allowClaims = !paused || probe;
        int        claims = 0;
        bool       mintClosed = false;
        for (std::size_t offset = 0; offset < candidates.size() && claims < MAX_REQUESTS_PER_PASS; ++offset) {
            const auto& candidate = candidates[(start + offset) % candidates.size()];
            const auto  result = step(candidate, allowClaims, probe, mintClosed);
            if (result == StepResult::STOP) {
                break;
            }
            if (result == StepResult::CLAIMED) {
                ++claims;
                drainCursor = candidate.rid;
                if (probe) {
                    probePasses = 0;
                    spdlog::info("npc_registration_probe rid={}", candidate.rid);
                    break;
                }
            }
        }
    }
}
