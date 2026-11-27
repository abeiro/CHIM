// Two-step dialogue actions. See DialogueActions.h and docs/design/dialogue-actions.md.

#include "features/dialogue/DialogueActions.h"

#include "core/AgentRegistry.h"
#include "core/Text.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/orders/CompanionOrders.h"
#include "features/trading/ConfirmedTrading.h"
#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorInventory.h"
#include "skyrim/Papyrus.h"
#include "ui/ChatView.h"

#include <string_view>

namespace chim {
    namespace {
        // The text at argObject[argKey], or empty when it is missing or not a string.
        std::string text(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return {};
            }
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        // The integer at argObject[argKey], or 0 when it is missing or not an integer.
        std::int64_t integer(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return 0;
            }
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_number_integer() ? found->get<std::int64_t>() : 0;
        }

        // Appends argPart to argText unless that would pass argLimit bytes; returns false when it did not fit.
        bool appendBounded(std::string& argText, std::string_view argPart, std::size_t argLimit) {
            if (argText.size() + argPart.size() > argLimit) {
                return false;
            }
            argText.append(argPart);
            return true;
        }
    }

    DialogueActions& DialogueActions::get() {
        static DialogueActions instance;
        return instance;
    }

    void DialogueActions::onMessage(std::int64_t argMessageId, std::uint64_t argOriginEpoch, const nlohmann::json& argPayload) {
        // The message must belong to the session it was fetched for; every action is then checked by its owner.
        const auto sessionId = text(argPayload, "session_id");
        const auto session = LoadEpoch::sessionOf(argOriginEpoch);
        if (!session || session->sessionId != sessionId || !LoadEpoch::matches(*session)) {
            spdlog::info("dialogue_action_dropped message_id={} reason=other_session", argMessageId);
            return;
        }
        const auto result = argPayload.value("result", nlohmann::json::object());
        const auto chainId = text(argPayload, "chain_id");
        const auto requestId = text(argPayload, "origin_request_id");
        const auto action = text(result, "action");
        if (text(result, "kind") == "director_no_action") {
            if (!chainId.empty() && CompanionOrders::get().withdrawOffer(chainId)) {
                if (const auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([session = *session]() {
                        if (LoadEpoch::matches(session)) {
                            ChatView::addLine({}, "Director Mode found no supported order.", "system");
                        }
                    });
                }
            }
            return;
        }
        if (text(result, "kind") != "npc_action" || chainId.empty()) {
            spdlog::warn("dialogue_action_ignored message_id={} reason=malformed", argMessageId);
            return;
        }
        spdlog::info("dialogue_action_received message_id={} action={} chain_id={}", argMessageId, action, chainId);

        if (result.contains(CompanionOrders::RESULT_FIELD)) {
            if (auto order = CompanionOrders::get().takeActionOrder(result, chainId, requestId, sessionId)) {
                CompanionOrders::get().queue(std::move(*order));
            }
        }
        if (action == "offer_sale" && result.contains(ConfirmedTrading::RESULT_FIELD)) {
            // The reply this sale belongs to may still be in the ordered fetch queue, so the sale waits
            // until that reply is accepted for playback. A speech line is not built here.
            ConfirmedTrading::get().takeActionOffer(result, chainId, requestId, sessionId);
        }
        const auto inspect = result.find("inspect");
        if (action == "inspect" && inspect != result.end() && inspect->is_object()) {
            const auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) {
                return;
            }
            tasks->AddTask([this, argMessageId, session = *session, owner = text(result, "owner_rid"), characterId = integer(result, "character_id"),
                               targetRid = text(*inspect, "target_rid"), targetName = text(*inspect, "target_name"), chainId]() {
                startInspect(argMessageId, session, owner, characterId, targetRid, targetName, chainId);
            });
        }
    }

    void DialogueActions::startInspect(std::int64_t argMessageId, const LoadSession& argSession, const std::string& argOwnerRid,
        std::int64_t argCharacterId, const std::string& argTargetRid, const std::string& argTargetName, const std::string& argChainId) {
        // Game thread. The NPC must still be the managed agent the server named, and both actors loaded.
        if (!LoadEpoch::matches(argSession)) {
            return;
        }
        const auto npcId = ReferenceResolver::parseRid(argOwnerRid);
        const auto targetId = ReferenceResolver::parseRid(argTargetRid);
        auto* npc = npcId ? RE::TESForm::LookupByID<RE::Actor>(*npcId) : nullptr;
        auto* target = targetId ? RE::TESForm::LookupByID<RE::Actor>(*targetId) : nullptr;
        const auto agent = AgentRegistry::get().find(argOwnerRid);
        if (!npc || !target || npc == target || !npc->Is3DLoaded() || !target->Is3DLoaded() || npc->IsDead() || npc->IsInCombat() ||
            !agent || agent->state != Agent::State::MANAGED || agent->characterId != argCharacterId || agent->sessionId != argSession.sessionId) {
            spdlog::info("dialogue_action_rejected message_id={} action=inspect reason=actors_unavailable", argMessageId);
            return;
        }
        const auto actionId = std::to_string(argMessageId);
        {
            std::lock_guard lock(mutex);
            // One inspection per NPC: a newer one replaces any still running.
            std::erase_if(pending, [npcFormId = *npcId](const auto& argEntry) { return argEntry.second.npcId == npcFormId; });
            pending[actionId] = Pending{argMessageId, argSession, *npcId, *targetId,
                argTargetName.empty() ? Text::from(target->GetDisplayFullName()) : argTargetName, argChainId, {}, Clock::now() + ACTION_LIFETIME};
        }
        spdlog::info("dialogue_action_started message_id={} action=inspect npc={:08X} target={:08X}", argMessageId, *npcId, *targetId);
        Papyrus::inspectTarget(npc, target, actionId);
    }

    bool DialogueActions::sendObservation(RE::Actor* argNpc, RE::Actor* argTarget, const std::string& argActionId) {
        // Game thread (Papyrus native). Reads the target now, as the NPC stands by it.
        if (!argNpc || !argTarget) {
            return false;
        }
        std::lock_guard lock(mutex);
        const auto found = pending.find(argActionId);
        if (found == pending.end() || found->second.npcId != argNpc->GetFormID() || found->second.targetId != argTarget->GetFormID() ||
            !LoadEpoch::matches(found->second.session) || Clock::now() >= found->second.expires) {
            spdlog::info("dialogue_action_observation_refused action_id={}", argActionId);
            return false;
        }
        found->second.observation = describe(argTarget, found->second.targetName);
        spdlog::info("dialogue_action_observed action_id={} target={:08X} dead={} bytes={}", argActionId, argTarget->GetFormID(), argTarget->IsDead(),
            found->second.observation.size());
        return true;
    }

    bool DialogueActions::requestDialogue(RE::Actor* argNpc, const std::string& argActionId) {
        // Game thread (Papyrus native). The action ends here, sent or not.
        if (!argNpc) {
            return false;
        }
        Pending action;
        {
            std::lock_guard lock(mutex);
            const auto found = pending.find(argActionId);
            if (found == pending.end()) {
                spdlog::info("dialogue_action_follow_up_dropped action_id={} reason=not_running", argActionId);
                return false;
            }
            action = std::move(found->second);
            pending.erase(found);
        }
        if (action.npcId != argNpc->GetFormID() || action.observation.empty() || !LoadEpoch::matches(action.session) ||
            Clock::now() >= action.expires) {
            spdlog::info("dialogue_action_follow_up_dropped action_id={}", argActionId);
            return false;
        }
        const bool sent = DialogueRequests::sendActionResult(argNpc, action.observation, action.messageId, action.session);
        spdlog::info("dialogue_action_follow_up action_id={} sent={}", argActionId, sent);
        return sent;
    }

    void DialogueActions::clear() {
        std::lock_guard lock(mutex);
        pending.clear();
    }

    std::string DialogueActions::describe(RE::Actor* argTarget, const std::string& argTargetName) {
        // A living actor shows only what it wears and wields; a dead one is searched, gold included.
        const bool dead = argTarget->IsDead();
        const auto snapshot = ActorInventory::read(argTarget);
        std::string observation = argTargetName + (dead ? " is dead. Searching the body, you find: " : " is alive. You see them wearing or holding: ");
        bool any = false;
        bool complete = !snapshot.truncated;
        for (const auto& item : snapshot.items) {
            if ((!dead && !item.equipped) || item.name.empty() || item.count <= 0) {
                continue;
            }
            const auto entry = (any ? "; " : "") + item.name + (item.count > 1 ? " x" + std::to_string(item.count) : "");
            if (!appendBounded(observation, entry, OBSERVATION_BYTES - 64)) {
                complete = false;
                break;
            }
            any = true;
        }
        if (!any) {
            observation += dead ? "nothing" : "nothing notable";
        }
        if (dead && snapshot.gold > 0) {
            observation += "; " + std::to_string(snapshot.gold) + " gold";
        }
        observation += complete ? "." : "; and more you did not list.";
        return observation;
    }
}
