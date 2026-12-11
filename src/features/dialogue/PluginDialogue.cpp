// Direct-line Papyrus plugin actions. See PluginDialogue.h.

#include "features/dialogue/PluginDialogue.h"
#include "skyrim/GameTask.h"

#include "core/AgentRegistry.h"
#include "core/Config.h"
#include "features/connection/ServerHandshake.h"
#include "features/dialogue/DialoguePluginAction.h"
#include "features/interact/PluginActions.h"
#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorApproach.h"
#include "skyrim/ActorCondition.h"

#include <spdlog/spdlog.h>

#include <algorithm>

namespace chim {
    namespace {
        // The player's reference, the only target besides the answering NPC.
        constexpr RE::FormID PLAYER_FORM_ID = 0x14;
        // The most of [Dialogue] listen distance a player target may be away from the NPC, in game units.
        constexpr float MAX_PLAYER_TARGET_DISTANCE = 4096.0f;

        // The text at argObject[argKey], or empty when it is missing or not a string.
        std::string text(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return {};
            }
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        // The integer at argObject[argKey], or nothing when it is missing or not a JSON integer.
        std::optional<std::int64_t> integer(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return std::nullopt;
            }
            const auto found = argObject.find(argKey);
            if (found == argObject.end() || !found->is_number_integer()) {
                return std::nullopt;
            }
            return found->get<std::int64_t>();
        }

        // Posts one refusal, or drops it when the load has already moved on.
        void settle(const std::optional<ActionReceipt>& argReceipt, const char* argOutcome, const char* argReason, bool argDiscard) {
            if (!argReceipt) {
                return;
            }
            if (argDiscard || !LoadEpoch::matches(argReceipt->session)) {
                ActionReceipts::get().discard(*argReceipt);
                return;
            }
            ActionReceipts::Outcome outcome = ActionReceipts::Outcome::UNKNOWN;
            const std::string_view name = argOutcome ? argOutcome : "";
            if (name == "refused") {
                outcome = ActionReceipts::Outcome::REFUSED;
            } else if (name == "cancelled") {
                outcome = ActionReceipts::Outcome::CANCELLED;
            } else if (name == "expired") {
                outcome = ActionReceipts::Outcome::EXPIRED;
            } else if (name == "failed") {
                outcome = ActionReceipts::Outcome::FAILED;
            }
            ActionReceipts::get().report(*argReceipt, outcome, argReason);
        }
    }

    PluginDialogue& PluginDialogue::get() {
        // One offer for the process. It is not saved.
        static PluginDialogue instance;
        return instance;
    }

    bool PluginDialogue::seenLocked(std::int64_t argMessageId) const {
        // A message already given a receipt, or already sent to the handler, is not run again.
        return std::find(settledIds.begin(), settledIds.end(), argMessageId) != settledIds.end();
    }

    void PluginDialogue::rememberLocked(std::int64_t argMessageId) {
        // Bound the memory to this load. The oldest id is forgotten first; the registry still rejects a replay.
        if (seenLocked(argMessageId)) {
            return;
        }
        if (settledIds.size() == 32) {
            settledIds.erase(settledIds.begin());
        }
        settledIds.push_back(argMessageId);
    }

    nlohmann::json PluginDialogue::offer(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection) {
        // The listener has to be the managed actor this line is speaking to. The list itself has no target yet.
        if (!ActorCondition::onMainThread() || !LoadEpoch::matches(argSession) || argActor.IsPlayerRef() || argActor.IsDeleted() ||
            argActor.IsDisabled() || !argActor.Is3DLoaded()) {
            return nlohmann::json::array();
        }
        const auto rid = ReferenceResolver::toRid(argActor.GetFormID());
        const auto agent = AgentRegistry::get().find(rid);
        const auto handle = argActor.GetHandle().native_handle();
        if (!agent || agent->state != Agent::State::MANAGED || agent->characterId <= 0 || agent->sessionId != argSession.sessionId ||
            (agent->actorHandle != 0 && agent->actorHandle != handle)) {
            return nlohmann::json::array();
        }
        const auto entries = DialoguePluginAction::offerList(PluginActions::get().dialogueDeclarations());
        if (entries.empty()) {
            return entries;
        }
        std::lock_guard lock(mutex);
        activeChain = argChainId;
        activeConnection = argConnection;
        capturedOffer = Offer{argSession, argChainId, rid, argActor.GetFormID(), handle, agent->characterId, argConnection, std::nullopt, {}};
        auto& offered = capturedOffer->offeredRevisions;
        offered.reserve(entries.size());
        for (const auto& entry : entries) {
            offered.emplace_back(entry["id"].get<std::string>(), entry["rev"].get<std::uint64_t>());
        }
        return entries;
    }

    void PluginDialogue::noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection, const char* argReason) {
        // Replacing the line drops the offer before a late message can start it. An event already sent is only reported.
        {
            std::lock_guard lock(mutex);
            activeChain = argChainId;
            activeConnection = argConnection;
            const bool same = capturedOffer && argConnection && capturedOffer->chainId == argChainId && capturedOffer->connection == *argConnection;
            if (!same) {
                capturedOffer.reset();
            }
        }
        PluginActions::get().cancelDialogueChain(argChainId, argReason ? argReason : "superseded");
    }

    void PluginDialogue::withdrawOffer(const std::string& argChainId) {
        // The request was not queued, so the server was not given this list.
        std::lock_guard lock(mutex);
        if (capturedOffer && capturedOffer->chainId == argChainId) {
            capturedOffer.reset();
        }
    }

    void PluginDialogue::onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload,
        std::optional<ActionReceipt> argReceipt) {
        // The fixed action name is checked by the caller. This reads the object and the line that offered it.
        const auto result = argPayload.value("result", nlohmann::json::object());
        const auto chainId = text(argPayload, "chain_id");
        const auto owner = text(result, "owner_rid");
        const auto characterId = integer(result, "character_id");
        const auto field = result.find(DialoguePluginAction::RESULT_FIELD);
        const auto parsed = field != result.end() ? DialoguePluginAction::parse(*field) : std::nullopt;
        const auto connection = ServerHandshake::get().dialoguePluginActionsGeneration();
        DialoguePluginAction::IncomingAction incoming;
        incoming.messageId = argMessageId;
        incoming.epoch = argSession.localEpoch;
        incoming.sessionId = argSession.sessionId;
        incoming.chainId = chainId;
        incoming.ownerRid = owner;
        incoming.characterId = characterId ? *characterId : 0;
        incoming.loadReady = LoadEpoch::matches(argSession);
        incoming.connectionLive = connection.has_value();
        incoming.connection = connection ? *connection : 0;
        incoming.parsed = parsed.has_value() && characterId && *characterId > 0 && !chainId.empty() && !owner.empty();
        if (parsed) {
            incoming.action = *parsed;
        }
        Start ready;
        DialoguePluginAction::Decision decision;
        bool replay = false;
        {
            std::lock_guard lock(mutex);
            if (seenLocked(argMessageId)) {
                replay = true;
            } else {
                DialoguePluginAction::CapturedLine line;
                if (capturedOffer) {
                    line.present = true;
                    line.epoch = capturedOffer->session.localEpoch;
                    line.sessionId = capturedOffer->session.sessionId;
                    line.chainId = capturedOffer->chainId;
                    line.connection = capturedOffer->connection;
                    line.ownerRid = capturedOffer->ownerRid;
                    line.characterId = capturedOffer->characterId;
                    line.acceptedMessageId = capturedOffer->acceptedMessageId;
                    line.offeredRevisions = capturedOffer->offeredRevisions;
                }
                const bool sameChain = activeChain == chainId && activeConnection && connection && *activeConnection == *connection;
                if (!sameChain) {
                    line.present = false;
                }
                const auto registration = incoming.parsed ? PluginActions::get().registrationOf(incoming.action.id) : DialoguePluginAction::Registration{};
                decision = DialoguePluginAction::route(line, incoming, registration, PluginActions::get().attemptOpen());
                if (decision.kind != DialoguePluginAction::Decision::Kind::Replay) {
                    rememberLocked(argMessageId);
                }
                if (decision.kind == DialoguePluginAction::Decision::Kind::Dispatch && capturedOffer) {
                    capturedOffer->acceptedMessageId = argMessageId;
                    ready = Start{argMessageId, capturedOffer->session, capturedOffer->chainId, capturedOffer->ownerRid, capturedOffer->actorId,
                        capturedOffer->actorHandle, capturedOffer->characterId, capturedOffer->connection, incoming.action.id, incoming.action.revision,
                        incoming.action.targetRid, static_cast<float>(incoming.action.value), argReceipt};
                }
            }
        }
        if (replay || decision.kind == DialoguePluginAction::Decision::Kind::Replay) {
            spdlog::info("plugin_action_replay message_id={}", argMessageId);
            return;
        }
        if (decision.kind == DialoguePluginAction::Decision::Kind::Discard) {
            spdlog::info("plugin_action_dropped message_id={} reason=load", argMessageId);
            settle(argReceipt, nullptr, nullptr, true);
            return;
        }
        if (decision.kind == DialoguePluginAction::Decision::Kind::Report) {
            spdlog::info("plugin_action_rejected message_id={} reason={}", argMessageId, decision.reason ? decision.reason : "");
            settle(argReceipt, decision.outcome, decision.reason, false);
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::info("plugin_action_rejected message_id={} reason=helper_unavailable", argMessageId);
            settle(ready.receipt, "failed", "helper_unavailable", false);
            return;
        }
        GameTask::add(tasks, [this, ready = std::move(ready)]() mutable { request(std::move(ready)); });
    }

    void PluginDialogue::request(Start argStart) {
        // Game thread. The line and the registration are read again before the handler event.
        if (!LoadEpoch::matches(argStart.session)) {
            spdlog::info("plugin_action_dropped message_id={} reason=load", argStart.messageId);
            settle(argStart.receipt, nullptr, nullptr, true);
            return;
        }
        if (!ActorCondition::onMainThread()) {
            spdlog::info("plugin_action_rejected message_id={} reason=actors_unavailable", argStart.messageId);
            settle(argStart.receipt, "refused", "actors_unavailable", false);
            return;
        }
        const auto connection = ServerHandshake::get().dialoguePluginActionsGeneration();
        const auto targetId = ReferenceResolver::parseRid(argStart.targetRid);
        DialoguePluginAction::Decision decision;
        {
            std::lock_guard lock(mutex);
            DialoguePluginAction::CapturedLine line;
            if (capturedOffer) {
                line.present = true;
                line.epoch = capturedOffer->session.localEpoch;
                line.sessionId = capturedOffer->session.sessionId;
                line.chainId = capturedOffer->chainId;
                line.connection = capturedOffer->connection;
                line.ownerRid = capturedOffer->ownerRid;
                line.characterId = capturedOffer->characterId;
                line.acceptedMessageId = capturedOffer->acceptedMessageId;
                line.offeredRevisions = capturedOffer->offeredRevisions;
            }
            const bool sameChain = activeChain == argStart.chainId && activeConnection && connection && *activeConnection == *connection &&
                capturedOffer && capturedOffer->chainId == argStart.chainId && capturedOffer->actorId == argStart.actorId;
            if (!sameChain) {
                line.present = false;
            } else if (line.acceptedMessageId && *line.acceptedMessageId == argStart.messageId) {
                // This task is the message that reserved the offer, not a second copy of it.
                line.acceptedMessageId.reset();
            }
            DialoguePluginAction::IncomingAction incoming;
            incoming.messageId = argStart.messageId;
            incoming.epoch = argStart.session.localEpoch;
            incoming.sessionId = argStart.session.sessionId;
            incoming.chainId = argStart.chainId;
            incoming.ownerRid = argStart.ownerRid;
            incoming.characterId = argStart.characterId;
            incoming.loadReady = true;
            incoming.connectionLive = connection.has_value();
            incoming.connection = connection ? *connection : 0;
            incoming.parsed = targetId.has_value();
            incoming.action.id = argStart.actionId;
            incoming.action.revision = argStart.revision;
            incoming.action.targetRid = argStart.targetRid;
            incoming.action.value = argStart.value;
            decision = DialoguePluginAction::route(line, incoming, PluginActions::get().registrationOf(argStart.actionId), PluginActions::get().attemptOpen());
        }
        if (decision.kind == DialoguePluginAction::Decision::Kind::Replay) {
            return;
        }
        if (decision.kind == DialoguePluginAction::Decision::Kind::Discard) {
            settle(argStart.receipt, nullptr, nullptr, true);
            return;
        }
        if (decision.kind != DialoguePluginAction::Decision::Kind::Dispatch) {
            const char* reason = decision.reason ? decision.reason : "superseded";
            spdlog::info("plugin_action_rejected message_id={} reason={}", argStart.messageId, reason);
            settle(argStart.receipt, decision.outcome ? decision.outcome : "cancelled", reason, false);
            return;
        }
        // route() allowed only the answering NPC or the player. The NPC must still be the loaded actor of the line,
        // and a player target must still be within hearing of it (same cell or worldspace), so a handler never acts
        // on a player who walked away or an NPC that is gone.
        auto* npc = RE::TESForm::LookupByID<RE::Actor>(argStart.actorId);
        auto* player = RE::PlayerCharacter::GetSingleton();
        const bool npcLive = npc && npc->GetHandle().native_handle() == argStart.actorHandle && npc->Is3DLoaded() && !npc->IsDeleted() &&
            !npc->IsDisabled();
        const auto reach = std::min(Config::get().listenDistance, MAX_PLAYER_TARGET_DISTANCE) + ActorApproach::ARRIVED_DISTANCE;
        const auto gap = npcLive && player ? ActorApproach::distance(npc, player) : -1.0f;
        if (!npcLive || (*targetId == PLAYER_FORM_ID && (gap < 0.0f || gap > reach))) {
            const char* reason = npcLive ? "out_of_reach" : "actors_unavailable";
            spdlog::info("plugin_action_rejected message_id={} reason={} gap={:.0f}", argStart.messageId, reason, gap);
            settle(argStart.receipt, "refused", reason, false);
            return;
        }
        PluginActions::DialogueCall call;
        call.id = argStart.actionId;
        call.revision = argStart.revision;
        call.value = argStart.value;
        call.actorId = argStart.actorId;
        call.actorHandle = argStart.actorHandle;
        call.characterId = argStart.characterId;
        call.targetId = *targetId;
        call.chainId = argStart.chainId;
        call.session = argStart.session;
        call.receipt = std::move(argStart.receipt);
        PluginActions::get().beginDialogue(std::move(call));
    }

    void PluginDialogue::onDisconnected() {
        // The receipt generation has already moved. Drop the attempt here so a late handler report cannot post it.
        {
            std::lock_guard lock(mutex);
            capturedOffer.reset();
            activeChain.clear();
            activeConnection.reset();
            settledIds.clear();
        }
        PluginActions::get().dropDialogueAttempt();
    }

    void PluginDialogue::clear() {
        // The offer belonged to the load that just ended.
        std::unique_lock lock(mutex);
        capturedOffer.reset();
        activeChain.clear();
        activeConnection.reset();
        settledIds.clear();
        lock.unlock();
        PluginActions::get().dropDialogueAttempt();
    }
}
