// Two-step dialogue actions. See DialogueActions.h and docs/design/dialogue-actions.md.

#include "features/dialogue/DialogueActions.h"

#include "core/AgentRegistry.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "features/dialogue/ActionReceipts.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/dialogue/EndConversation.h"
#include "features/dialogue/EquipGear.h"
#include "features/dialogue/SheatheWeapon.h"
#include "features/orders/CompanionOrders.h"
#include "features/trading/ConfirmedTrading.h"
#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorInventory.h"
#include "skyrim/NpcSurroundings.h"
#include "skyrim/Papyrus.h"
#include "ui/ChatView.h"

#include <algorithm>
#include <string_view>
#include <vector>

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

        // The look text for argScan, nearest first, within the observation byte cap. One state cue
        // per actor, in the donor order. A cut list says so instead of reading as complete.
        std::string describeSurroundings(const SurroundingsScan& argScan) {
            std::string observation = "You look around from where you stand. Nearby: ";
            if (argScan.actors.empty()) {
                observation += argScan.truncated ? "too many to list." : "nobody.";
                return observation;
            }
            bool any = false;
            bool complete = !argScan.truncated;
            for (const auto& actor : argScan.actors) {
                std::string entry = actor.name;
                if (actor.creature) {
                    entry += " (creature)";
                }
                if (actor.dead) {
                    entry += " (dead)";
                } else if (actor.hostile) {
                    entry += " (hostile)";
                } else if (actor.busy) {
                    entry += " (busy)";
                } else if (actor.inCombat) {
                    entry += " (in combat)";
                } else if (actor.restrained) {
                    entry += " (restrained)";
                } else if (actor.unconscious) {
                    entry += " (unconscious)";
                } else if (actor.sleeping) {
                    entry += " (sleeping)";
                }
                const std::string piece = (any ? ", " : "") + entry;
                if (!appendBounded(observation, piece, DialogueActions::OBSERVATION_BYTES - 64)) {
                    complete = false;
                    break;
                }
                any = true;
            }
            if (!any) {
                observation += complete ? "nobody." : "too many to list.";
                return observation;
            }
            observation += complete ? "." : ", and more nearby than this list holds.";
            return observation;
        }

        // The answering NPC's own stacks, equipped first, within the observation byte cap. Counts stay
        // on every named stack. Gold is stated only when the reader finished the container.
        std::string describeInventory(const InventorySnapshot& argSnapshot) {
            auto items = argSnapshot.items;
            std::sort(items.begin(), items.end(), [](const InventoryItem& argLeft, const InventoryItem& argRight) {
                if (argLeft.equipped != argRight.equipped) {
                    return argLeft.equipped;
                }
                if (argLeft.name != argRight.name) {
                    return argLeft.name < argRight.name;
                }
                return argLeft.formId < argRight.formId;
            });
            std::string observation = "You check what you are carrying: ";
            bool any = false;
            bool complete = !argSnapshot.truncated;
            for (const auto& item : items) {
                if (item.name.empty() || item.count <= 0) {
                    continue;
                }
                std::string entry = item.name + " x" + std::to_string(item.count);
                if (item.equipped) {
                    entry += " (equipped)";
                }
                const std::string piece = (any ? "; " : "") + entry;
                if (!appendBounded(observation, piece, DialogueActions::OBSERVATION_BYTES - 64)) {
                    complete = false;
                    break;
                }
                any = true;
            }
            if (complete && argSnapshot.gold > 0) {
                const std::string gold = (any ? "; " : "") + std::to_string(argSnapshot.gold) + " gold";
                if (!appendBounded(observation, gold, DialogueActions::OBSERVATION_BYTES - 64)) {
                    complete = false;
                } else {
                    any = true;
                }
            }
            if (!any) {
                observation += complete ? "nothing." : "more than this list holds.";
                return observation;
            }
            observation += complete ? "." : "; and more you did not list.";
            return observation;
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

        // A receipt follows the action the message names. An order and an inspect in one message still
        // both run; only the named action is reported.
        const auto receipt = ActionReceipts::prepare(argMessageId, argPayload, *session);
        if (action == EndConversation::ACTION) {
            const auto flag = result.find(EndConversation::RESULT_FIELD);
            if (flag != result.end() && flag->is_boolean() && flag->get<bool>() &&
                !result.contains(CompanionOrders::RESULT_FIELD)) {
                // The closing line may already have finished, or it may still be queued.
                EndConversation::get().onAction(argMessageId, *session, argPayload, receipt);
            } else if (receipt) {
                ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
            }
            return;
        }
        if (action == SheatheWeapon::ACTION) {
            const auto flag = result.find(SheatheWeapon::RESULT_FIELD);
            if (flag != result.end() && flag->is_boolean() && flag->get<bool>() &&
                !result.contains(CompanionOrders::RESULT_FIELD)) {
                // The actor is checked again on the game thread. There is no closing line to wait for.
                SheatheWeapon::get().onAction(argMessageId, *session, argPayload, receipt);
            } else if (receipt) {
                ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
            }
            return;
        }
        if (action == EquipGear::ACTION) {
            const auto gear = result.find(EquipGear::RESULT_FIELD);
            if (gear != result.end() && gear->is_object() && !result.contains(CompanionOrders::RESULT_FIELD)) {
                // The actor and the captured stack are checked again on the game thread.
                EquipGear::get().onAction(argMessageId, *session, argPayload, receipt);
            } else if (receipt) {
                ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
            }
            return;
        }
        const bool reportOrder = receipt && action != "inspect" && action != SURROUNDINGS_ACTION && action != CHECK_INVENTORY_ACTION;
        if (result.contains(CompanionOrders::RESULT_FIELD)) {
            auto taken = CompanionOrders::get().takeActionOrder(result, chainId, requestId, sessionId);
            if (taken.command) {
                if (reportOrder) {
                    taken.command->receipt = receipt;
                }
                CompanionOrders::get().queue(std::move(*taken.command));
            } else if (reportOrder && taken.refusal) {
                ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::REFUSED, taken.refusal);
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
                if (receipt) {
                    ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::FAILED, "helper_unavailable");
                }
                return;
            }
            const auto inspectReceipt = receipt;
            tasks->AddTask([this, argMessageId, session = *session, owner = text(result, "owner_rid"), characterId = integer(result, "character_id"),
                               targetRid = text(*inspect, "target_rid"), targetName = text(*inspect, "target_name"), chainId, inspectReceipt]() {
                startInspect(argMessageId, session, owner, characterId, targetRid, targetName, chainId, inspectReceipt);
            });
        } else if (action == "inspect" && receipt) {
            ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
        }
        const auto surroundingsFlag = result.find(SURROUNDINGS_ACTION);
        const bool surroundings = surroundingsFlag != result.end() && surroundingsFlag->is_boolean() && surroundingsFlag->get<bool>();
        if (action == SURROUNDINGS_ACTION && surroundings) {
            const auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) {
                if (receipt) {
                    ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::FAILED, "helper_unavailable");
                }
                return;
            }
            const auto surroundingsReceipt = receipt;
            tasks->AddTask([this, argMessageId, session = *session, owner = text(result, "owner_rid"),
                               characterId = integer(result, "character_id"), chainId, surroundingsReceipt]() {
                startSurroundings(argMessageId, session, owner, characterId, chainId, surroundingsReceipt);
            });
        } else if (action == SURROUNDINGS_ACTION && receipt) {
            ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
        }
        const auto inventoryFlag = result.find(CHECK_INVENTORY_ACTION);
        const bool checkInventory = inventoryFlag != result.end() && inventoryFlag->is_boolean() && inventoryFlag->get<bool>();
        if (action == CHECK_INVENTORY_ACTION && checkInventory) {
            const auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) {
                if (receipt) {
                    ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::FAILED, "helper_unavailable");
                }
                return;
            }
            const auto inventoryReceipt = receipt;
            tasks->AddTask([this, argMessageId, session = *session, owner = text(result, "owner_rid"),
                               characterId = integer(result, "character_id"), chainId, inventoryReceipt]() {
                startCheckInventory(argMessageId, session, owner, characterId, chainId, inventoryReceipt);
            });
        } else if (action == CHECK_INVENTORY_ACTION && receipt) {
            ActionReceipts::get().report(*receipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
        }
    }

    std::optional<ActionReceipt> DialogueActions::takeReceipt(Pending& argPending) {
        // One report per inspect. The caller posts after it releases the lock.
        if (argPending.receiptSettled || !argPending.receipt) {
            return std::nullopt;
        }
        argPending.receiptSettled = true;
        auto receipt = std::move(*argPending.receipt);
        argPending.receipt.reset();
        return receipt;
    }

    void DialogueActions::startInspect(std::int64_t argMessageId, const LoadSession& argSession, const std::string& argOwnerRid,
        std::int64_t argCharacterId, const std::string& argTargetRid, const std::string& argTargetName, const std::string& argChainId,
        std::optional<ActionReceipt> argReceipt) {
        // Game thread. The NPC must still be the managed agent the server named, and both actors loaded.
        // A Background Life drive is left in place: this walk does not take the NPC's package, so the drive
        // can pull the NPC back. The helper reports that as out_of_reach; nothing here claims the NPC arrived.
        if (!LoadEpoch::matches(argSession)) {
            if (argReceipt) {
                ActionReceipts::get().discard(*argReceipt);
            }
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
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::REFUSED, "actors_unavailable");
            }
            return;
        }
        const auto actionId = std::to_string(argMessageId);
        const auto helperToken = Uuid::random();
        std::vector<ActionReceipt> replaced;
        {
            std::lock_guard lock(mutex);
            // One inspection per NPC: a newer one replaces any still running.
            for (auto entry = pending.begin(); entry != pending.end();) {
                if (entry->second.npcId != *npcId) {
                    ++entry;
                    continue;
                }
                if (auto receipt = takeReceipt(entry->second)) {
                    replaced.push_back(std::move(*receipt));
                }
                entry = pending.erase(entry);
            }
            pending[actionId] = Pending{argMessageId, argSession, *npcId, *targetId,
                argTargetName.empty() ? Text::from(target->GetDisplayFullName()) : argTargetName, argChainId, helperToken, {},
                std::move(argReceipt), false, Clock::now() + ACTION_LIFETIME};
        }
        for (const auto& receipt : replaced) {
            ActionReceipts::get().report(receipt, ActionReceipts::Outcome::CANCELLED, "replaced");
        }
        spdlog::info("dialogue_action_started message_id={} action=inspect npc={:08X} target={:08X}", argMessageId, *npcId, *targetId);
        if (Papyrus::inspectTarget(npc, target, actionId, helperToken)) {
            return;
        }
        // The helper never started, so the pending row would never hear from it.
        std::optional<ActionReceipt> failed;
        {
            std::lock_guard lock(mutex);
            const auto found = pending.find(actionId);
            if (found != pending.end() && found->second.helperToken == helperToken) {
                failed = takeReceipt(found->second);
                pending.erase(found);
            }
        }
        if (failed) {
            ActionReceipts::get().report(*failed, ActionReceipts::Outcome::FAILED, "helper_unavailable");
        }
    }

    void DialogueActions::startSurroundings(std::int64_t argMessageId, const LoadSession& argSession, const std::string& argOwnerRid,
        std::int64_t argCharacterId, const std::string& argChainId, std::optional<ActionReceipt> argReceipt) {
        // Game thread. The NPC must still be the managed agent the server named. There is no target.
        // A pending inspect for this NPC is replaced here; a helper already waiting in Papyrus is not
        // stopped, and its later native call finds no row.
        if (!LoadEpoch::matches(argSession)) {
            if (argReceipt) {
                ActionReceipts::get().discard(*argReceipt);
            }
            return;
        }
        const auto npcId = ReferenceResolver::parseRid(argOwnerRid);
        auto* npc = npcId ? RE::TESForm::LookupByID<RE::Actor>(*npcId) : nullptr;
        const auto agent = AgentRegistry::get().find(argOwnerRid);
        if (!npc || !npc->Is3DLoaded() || npc->IsDead() || npc->IsInCombat() || !agent || agent->state != Agent::State::MANAGED ||
            agent->characterId != argCharacterId || agent->sessionId != argSession.sessionId) {
            spdlog::info("dialogue_action_rejected message_id={} action=inspect_surroundings reason=actors_unavailable", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::REFUSED, "actors_unavailable");
            }
            return;
        }
        std::vector<ActionReceipt> replaced;
        {
            std::lock_guard lock(mutex);
            for (auto entry = pending.begin(); entry != pending.end();) {
                if (entry->second.npcId != *npcId) {
                    ++entry;
                    continue;
                }
                if (auto taken = takeReceipt(entry->second)) {
                    replaced.push_back(std::move(*taken));
                }
                entry = pending.erase(entry);
            }
        }
        for (const auto& replacedReceipt : replaced) {
            ActionReceipts::get().report(replacedReceipt, ActionReceipts::Outcome::CANCELLED, "replaced");
        }
        const auto scan = NpcSurroundings::read(npc);
        if (!LoadEpoch::matches(argSession)) {
            if (argReceipt) {
                ActionReceipts::get().discard(*argReceipt);
            }
            return;
        }
        if (!scan.ready) {
            spdlog::info("dialogue_action_rejected message_id={} action=inspect_surroundings reason=scan_unavailable", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::FAILED, "scan_unavailable");
            }
            return;
        }
        const auto observation = describeSurroundings(scan);
        spdlog::info("dialogue_action_observed message_id={} action=inspect_surroundings npc={:08X} actors={} truncated={} bytes={}",
            argMessageId, *npcId, scan.actors.size(), scan.truncated, observation.size());
        if (argReceipt) {
            ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::APPLIED, "observation_captured");
        }
        const bool sent = DialogueRequests::sendActionResult(npc, observation, argMessageId, argSession, argChainId);
        spdlog::info("dialogue_action_follow_up message_id={} action=inspect_surroundings sent={}", argMessageId, sent);
    }

    void DialogueActions::startCheckInventory(std::int64_t argMessageId, const LoadSession& argSession, const std::string& argOwnerRid,
        std::int64_t argCharacterId, const std::string& argChainId, std::optional<ActionReceipt> argReceipt) {
        // Game thread. The NPC must still be the managed agent the server named. The donor command
        // reads that agent and ignores its optional target, so no other actor is opened here.
        // A pending inspect for this NPC is replaced; a helper already waiting in Papyrus is not stopped.
        if (!LoadEpoch::matches(argSession)) {
            if (argReceipt) {
                ActionReceipts::get().discard(*argReceipt);
            }
            return;
        }
        const auto npcId = ReferenceResolver::parseRid(argOwnerRid);
        auto* npc = npcId ? RE::TESForm::LookupByID<RE::Actor>(*npcId) : nullptr;
        const auto agent = AgentRegistry::get().find(argOwnerRid);
        if (!npc || !npc->Is3DLoaded() || npc->IsDead() || npc->IsInCombat() || !agent || agent->state != Agent::State::MANAGED ||
            agent->characterId != argCharacterId || agent->sessionId != argSession.sessionId) {
            spdlog::info("dialogue_action_rejected message_id={} action=check_inventory reason=actors_unavailable", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::REFUSED, "actors_unavailable");
            }
            return;
        }
        std::vector<ActionReceipt> replaced;
        {
            std::lock_guard lock(mutex);
            for (auto entry = pending.begin(); entry != pending.end();) {
                if (entry->second.npcId != *npcId) {
                    ++entry;
                    continue;
                }
                if (auto taken = takeReceipt(entry->second)) {
                    replaced.push_back(std::move(*taken));
                }
                entry = pending.erase(entry);
            }
        }
        for (const auto& replacedReceipt : replaced) {
            ActionReceipts::get().report(replacedReceipt, ActionReceipts::Outcome::CANCELLED, "replaced");
        }
        const auto snapshot = ActorInventory::read(npc);
        if (!LoadEpoch::matches(argSession)) {
            if (argReceipt) {
                ActionReceipts::get().discard(*argReceipt);
            }
            return;
        }
        const auto observation = describeInventory(snapshot);
        const bool goldKnown = !snapshot.truncated && snapshot.gold >= 0;
        spdlog::info("dialogue_action_observed message_id={} action=check_inventory npc={:08X} items={} gold_known={} truncated={} bytes={}",
            argMessageId, *npcId, snapshot.items.size(), goldKnown, snapshot.truncated, observation.size());
        if (argReceipt) {
            ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::APPLIED, "observation_captured");
        }
        // The observation already holds the inventory read. Do not take another snapshot for it.
        const bool sent = DialogueRequests::sendActionResult(npc, observation, argMessageId, argSession, argChainId, false);
        spdlog::info("dialogue_action_follow_up message_id={} action=check_inventory sent={}", argMessageId, sent);
    }

    bool DialogueActions::sendObservation(RE::Actor* argNpc, RE::Actor* argTarget, const std::string& argActionId) {
        // Game thread (Papyrus native). Reads the target now, as the NPC stands by it.
        if (!argNpc || !argTarget) {
            return false;
        }
        std::optional<ActionReceipt> receipt;
        ActionReceipts::Outcome outcome = ActionReceipts::Outcome::APPLIED;
        const char* reason = "observation_captured";
        {
            std::lock_guard lock(mutex);
            const auto found = pending.find(argActionId);
            const bool sameActors = found != pending.end() && found->second.npcId == argNpc->GetFormID() && found->second.targetId == argTarget->GetFormID();
            const bool current = sameActors && LoadEpoch::matches(found->second.session);
            const bool expired = current && Clock::now() >= found->second.expires;
            if (!current || expired) {
                spdlog::info("dialogue_action_observation_refused action_id={}", argActionId);
                // A call for other actors is ignored. The matching inspect, once its time is up, is expired.
                if (expired) {
                    receipt = takeReceipt(found->second);
                    outcome = ActionReceipts::Outcome::EXPIRED;
                    reason = "lifetime";
                }
                if (!receipt) {
                    return false;
                }
            } else {
                found->second.observation = describe(argTarget, found->second.targetName);
                spdlog::info("dialogue_action_observed action_id={} target={:08X} dead={} bytes={}", argActionId, argTarget->GetFormID(),
                    argTarget->IsDead(), found->second.observation.size());
                receipt = takeReceipt(found->second);
            }
        }
        if (receipt) {
            ActionReceipts::get().report(*receipt, outcome, reason);
        }
        return outcome == ActionReceipts::Outcome::APPLIED;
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
            // The observation report, when there was one, was already taken. This only covers a helper
            // that ended the row without one.
            if (!action.receiptSettled && action.receipt) {
                if (!LoadEpoch::matches(action.session)) {
                    ActionReceipts::get().discard(*action.receipt);
                } else if (Clock::now() >= action.expires) {
                    ActionReceipts::get().report(*action.receipt, ActionReceipts::Outcome::EXPIRED, "lifetime");
                } else if (action.npcId != argNpc->GetFormID()) {
                    ActionReceipts::get().report(*action.receipt, ActionReceipts::Outcome::REFUSED, "actors_unavailable");
                } else {
                    ActionReceipts::get().report(*action.receipt, ActionReceipts::Outcome::FAILED, "not_observed");
                }
            }
            return false;
        }
        const bool sent = DialogueRequests::sendActionResult(argNpc, action.observation, action.messageId, action.session);
        spdlog::info("dialogue_action_follow_up action_id={} sent={}", argActionId, sent);
        return sent;
    }

    bool DialogueActions::notifyInspectFailed(RE::Actor* argNpc, const std::string& argActionId, const std::string& argHelperToken,
        const std::string& argReason) {
        // Game thread. The helper stopped before sendActionObservation. The row stays until the token,
        // the NPC and the session all match, and only when nothing was observed yet.
        const bool known = argReason == "actors_unavailable" || argReason == "out_of_reach" || argReason == "interrupted";
        if (!known || argHelperToken.empty()) {
            spdlog::info("dialogue_action_failure_ignored action_id={} reason=unrecognized", argActionId);
            return false;
        }
        std::optional<ActionReceipt> receipt;
        ActionReceipts::Outcome outcome = ActionReceipts::Outcome::FAILED;
        const char* reason = argReason.c_str();
        bool discard = false;
        {
            std::lock_guard lock(mutex);
            const auto found = pending.find(argActionId);
            if (found == pending.end() || found->second.helperToken != argHelperToken || !argNpc || found->second.npcId != argNpc->GetFormID() ||
                !found->second.observation.empty() || found->second.receiptSettled) {
                spdlog::info("dialogue_action_failure_ignored action_id={}", argActionId);
                return false;
            }
            if (!LoadEpoch::matches(found->second.session)) {
                receipt = takeReceipt(found->second);
                pending.erase(found);
                discard = true;
            } else if (Clock::now() >= found->second.expires) {
                receipt = takeReceipt(found->second);
                pending.erase(found);
                outcome = ActionReceipts::Outcome::EXPIRED;
                reason = "lifetime";
            } else {
                receipt = takeReceipt(found->second);
                pending.erase(found);
            }
        }
        spdlog::info("dialogue_action_failed action_id={} reason={}", argActionId, discard ? "load_or_disconnect" : reason);
        if (!receipt) {
            return !discard;
        }
        if (discard) {
            ActionReceipts::get().discard(*receipt);
            return false;
        }
        ActionReceipts::get().report(*receipt, outcome, reason);
        return true;
    }

    void DialogueActions::clear() {
        // A load drops every inspect locally. Reports already copied out still fail their send check.
        ActionReceipts::get().invalidate();
        std::vector<ActionReceipt> dropped;
        {
            std::lock_guard lock(mutex);
            for (auto& entry : pending) {
                if (auto receipt = takeReceipt(entry.second)) {
                    dropped.push_back(std::move(*receipt));
                }
            }
            pending.clear();
        }
        for (const auto& receipt : dropped) {
            ActionReceipts::get().discard(receipt);
        }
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
