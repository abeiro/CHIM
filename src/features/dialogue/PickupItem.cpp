// Pick up item. The offer is built from NearbyLooseItems (what the NPC can see), then each reference is
// filtered again here: within 300 units, enabled, loaded, not activation-blocked, not held by a quest
// alias and not owned by anyone but the NPC or the player. The action runs once on the game thread with
// no walk. The receipt item_picked_up is sent only after the NPC's count of that base rose.

#include "features/dialogue/PickupItem.h"

#include "core/AgentRegistry.h"
#include "core/Text.h"
#include "features/connection/ServerHandshake.h"
#include "features/dialogue/InventoryDetail.h"
#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorApproach.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/GameTask.h"
#include "skyrim/NearbyLooseItems.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace chim {
    namespace {
        constexpr std::size_t MAX_NAME_BYTES = 160;
        constexpr std::size_t MAX_NPC_NAME_BYTES = 96;
        constexpr RE::FormID RUNTIME_PREFIX = 0xFF000000;

        // The text at argObject[argKey], or empty when it is missing or not a string.
        std::string text(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return {};
            }
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        // The integer at argObject[argKey], or nothing when it is missing or not an integer.
        std::optional<std::int64_t> integer(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return std::nullopt;
            }
            const auto found = argObject.find(argKey);
            if (found == argObject.end() || !found->is_number_integer()) {
                return std::nullopt;
            }
            try {
                return found->get<std::int64_t>();
            } catch (const nlohmann::json::exception&) {
                return std::nullopt;
            }
        }

        // True when argActor is asleep or waking. Sitting and riding are awake.
        bool sleeping(const RE::Actor& argActor) {
            switch (argActor.AsActorState()->GetSitSleepState()) {
                case RE::SIT_SLEEP_STATE::kWantToSleep:
                case RE::SIT_SLEEP_STATE::kWaitingForSleepAnim:
                case RE::SIT_SLEEP_STATE::kIsSleeping:
                case RE::SIT_SLEEP_STATE::kWantToWake:
                    return true;
                default:
                    return false;
            }
        }

        // A loose reference that may be picked up now: not an actor, enabled, loaded, not blocked and
        // not part of a quest. The base must be a stored form, never a runtime one.
        bool looseRef(RE::TESObjectREFR& argRef) {
            const auto* base = argRef.GetBaseObject();
            if (!base || base->GetFormID() == 0 || (base->GetFormID() & RUNTIME_PREFIX) == RUNTIME_PREFIX) {
                return false;
            }
            if (argRef.As<RE::Actor>() || argRef.IsPlayerRef() || argRef.IsDeleted() || argRef.IsDisabled() || !argRef.Is3DLoaded() ||
                argRef.IsActivationBlocked()) {
                return false;
            }
            return !argRef.extraList.HasType(RE::ExtraDataType::kAliasInstanceArray) && !argRef.HasQuestObject();
        }

        // The same reference argFormId still is, only while its handle and base are unchanged.
        RE::TESObjectREFR* liveRef(RE::FormID argFormId, std::uint32_t argHandle, RE::FormID argBaseId) {
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(argFormId);
            if (!ref || ref->GetFormID() != argFormId || ref->GetHandle().native_handle() != argHandle) {
                return nullptr;
            }
            const auto* base = ref->GetBaseObject();
            if (!base || base->GetFormID() != argBaseId) {
                return nullptr;
            }
            return ref;
        }

        // How many of argBase argActor carries, or nothing when the base is missing.
        std::optional<std::int32_t> carried(RE::Actor& argActor, RE::TESBoundObject* argBase) {
            if (!argBase) {
                return std::nullopt;
            }
            const auto counts = argActor.GetInventoryCounts();
            const auto found = counts.find(argBase);
            return found == counts.end() ? 0 : found->second;
        }
    }

    PickupItem& PickupItem::get() {
        // One instance for the process. The offer is not saved.
        static PickupItem instance;
        return instance;
    }

    std::optional<PickupItem::Gate> PickupItem::gate(RE::Actor& argActor, const LoadSession& argSession, std::int64_t argCharacterId,
        Block& argBlock) {
        // Game thread. The same managed-agent rule as Give Item. A package is not read and not changed.
        argBlock = Block::Unavailable;
        if (!ActorCondition::onMainThread() || !LoadEpoch::matches(argSession) || argActor.IsPlayerRef() || argActor.IsDeleted() ||
            argActor.IsDisabled() || !argActor.Is3DLoaded() || !argActor.GetParentCell() || !argActor.GetActorRuntimeData().currentProcess) {
            return std::nullopt;
        }
        const auto agent = AgentRegistry::get().find(ReferenceResolver::toRid(argActor.GetFormID()));
        const auto handle = argActor.GetHandle().native_handle();
        if (!agent || agent->state != Agent::State::MANAGED || agent->characterId <= 0 || agent->sessionId != argSession.sessionId ||
            (agent->actorHandle != 0 && agent->actorHandle != handle) || (argCharacterId != 0 && agent->characterId != argCharacterId)) {
            return std::nullopt;
        }
        argBlock = Block::Ineligible;
        if (argActor.AsActorState()->GetLifeState() != RE::ACTOR_LIFE_STATE::kAlive || sleeping(argActor) || argActor.IsInCombat()) {
            return std::nullopt;
        }
        return Gate{agent->characterId, handle};
    }

    bool PickupItem::freeToTake(RE::TESObjectREFR& argRef, RE::Actor& argActor) {
        // A faction owner, another NPC, or a cell owned by anyone else makes the item someone else's.
        const auto* owner = argRef.GetOwner();
        if (!owner) {
            if (const auto* cell = argRef.GetParentCell()) {
                owner = cell->GetOwner();
            }
        }
        if (!owner) {
            return true;
        }
        if (owner == argActor.GetActorBase() || owner == argActor.GetBaseObject() || owner == &argActor) {
            return true;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        return player && (owner == player->GetActorBase() || owner == player);
    }

    bool PickupItem::collectCandidates(RE::Actor& argActor, std::vector<Candidate>& argCandidates, nlohmann::json& argExposure) {
        // The visible scan is already nearest first and bounded. Each reference is looked up again here.
        argCandidates.clear();
        argExposure = nlohmann::json::array();
        const auto reading = NearbyLooseItems::read(&argActor, argActor.GetFormID());
        if (!reading) {
            return false;
        }
        std::unordered_map<RE::FormID, int> seen;
        for (const auto& item : reading->items) {
            ++seen[item.refId];
        }
        std::vector<Candidate> exposed;
        for (const auto& item : reading->items) {
            if (exposed.size() >= MAX_CANDIDATES) {
                break;
            }
            if (seen[item.refId] != 1) {
                continue;
            }
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(item.refId);
            if (!ref || ref->GetFormID() != item.refId || !looseRef(*ref) || ref->GetBaseObject()->GetFormID() != item.baseId ||
                !freeToTake(*ref, argActor)) {
                continue;
            }
            const float gap = ActorApproach::distance(&argActor, ref);
            if (gap < 0.0f || !std::isfinite(gap) || gap > CANDIDATE_RANGE) {
                continue;
            }
            Candidate row;
            row.formId = ref->GetFormID();
            row.nativeHandle = ref->GetHandle().native_handle();
            row.baseId = item.baseId;
            row.rid = ReferenceResolver::toRid(row.formId);
            row.baseRid = ReferenceResolver::toRid(row.baseId);
            row.name = InventoryDetail::cleanName(item.name, MAX_NAME_BYTES);
            if (row.name.empty() || row.nativeHandle == 0) {
                continue;
            }
            const float shown = std::clamp(std::round(gap * 100.0f) / 100.0f, 0.0f, CANDIDATE_RANGE);
            nlohmann::json entry = {{"rid", row.rid}, {"base_rid", row.baseRid}, {"name", row.name}, {"distance", shown}};
            try {
                (void)entry.dump();
            } catch (const nlohmann::json::type_error&) {
                continue;
            }
            argExposure.push_back(std::move(entry));
            exposed.push_back(std::move(row));
        }
        if (exposed.empty()) {
            argExposure = nlohmann::json::array();
            return false;
        }
        argCandidates = std::move(exposed);
        return true;
    }

    bool PickupItem::offer(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection,
        nlohmann::json& argCandidates) {
        // No list, or an empty list, means no flag either.
        argCandidates = nlohmann::json::array();
        if (argChainId.empty() || argConnection == 0) {
            return false;
        }
        Block block = Block::Unavailable;
        const auto opened = gate(argActor, argSession, 0, block);
        if (!opened) {
            return false;
        }
        std::vector<Candidate> candidates;
        nlohmann::json rows = nlohmann::json::array();
        if (!collectCandidates(argActor, candidates, rows)) {
            return false;
        }
        const auto npcName = Text::limit(Text::from(argActor.GetDisplayFullName()), MAX_NPC_NAME_BYTES);
        std::lock_guard lock(mutex);
        capturedOffer = Offer{argSession, argChainId, ReferenceResolver::toRid(argActor.GetFormID()), npcName, argActor.GetFormID(),
            opened->nativeHandle, opened->characterId, argConnection, std::move(candidates), std::nullopt};
        argCandidates = std::move(rows);
        spdlog::info("pickup_item_offered chain_id={} candidates={}", argChainId, argCandidates.size());
        return true;
    }

    void PickupItem::noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection) {
        // A queued pickup reads activeChain before it acts, so it reports superseded once this moves on.
        std::lock_guard lock(mutex);
        activeChain = argChainId;
        activeConnection = argConnection;
        const bool same = capturedOffer && argConnection && capturedOffer->chainId == argChainId && capturedOffer->connection == *argConnection;
        if (!same) {
            capturedOffer.reset();
        }
    }

    void PickupItem::withdrawOffer(const std::string& argChainId) {
        // The line never left the plugin, so an action for it is not one we offered.
        std::lock_guard lock(mutex);
        if (capturedOffer && capturedOffer->chainId == argChainId) {
            capturedOffer.reset();
        }
    }

    void PickupItem::finish(const Pending& argPending, ActionReceipts::Outcome argOutcome, const char* argReason, bool argApplied) {
        // item_picked_up is the only applied reason. A load drops the report instead of sending it.
        if (argApplied) {
            spdlog::info("pickup_item_applied message_id={} item={:08X} base={:08X}", argPending.messageId, argPending.item.formId,
                argPending.item.baseId);
            RE::DebugNotification(std::format("{} picks up {}.", argPending.npcName, argPending.item.name).c_str(), nullptr, false);
            if (argPending.receipt) {
                ActionReceipts::get().report(*argPending.receipt, ActionReceipts::Outcome::APPLIED, "item_picked_up");
            }
            return;
        }
        spdlog::info("pickup_item_result message_id={} reason={}", argPending.messageId, argReason ? argReason : "");
        if (!argPending.receipt) {
            return;
        }
        if (argReason && std::string_view(argReason) == "load") {
            ActionReceipts::get().discard(*argPending.receipt);
            return;
        }
        ActionReceipts::get().report(*argPending.receipt, argOutcome, argReason);
    }

    void PickupItem::onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload,
        std::optional<ActionReceipt> argReceipt) {
        // The nested object is exactly item_rid and base_rid, and names one row of this line's frozen list.
        const auto result = argPayload.value("result", nlohmann::json::object());
        const auto requestId = text(argPayload, "origin_request_id");
        const auto chainId = text(argPayload, "chain_id");
        const auto owner = text(result, "owner_rid");
        const auto characterId = integer(result, "character_id");
        const auto pick = result.find(RESULT_FIELD);
        const auto actorId = ReferenceResolver::parseRid(owner);
        const auto connection = ServerHandshake::get().pickupItemGeneration();
        const bool shaped = pick != result.end() && pick->is_object() && pick->size() == 2 && pick->contains("item_rid") && pick->contains("base_rid");
        const auto itemRid = shaped ? text(*pick, "item_rid") : std::string();
        const auto baseRid = shaped ? text(*pick, "base_rid") : std::string();
        const bool bound = !requestId.empty() && !chainId.empty() && actorId && characterId && *characterId > 0 && !itemRid.empty() && !baseRid.empty();
        if (!bound) {
            spdlog::info("pickup_item_rejected message_id={} reason=binding_mismatch", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
            }
            return;
        }
        std::optional<Pending> ready;
        bool replay = false;
        bool superseded = false;
        {
            std::lock_guard lock(mutex);
            const Candidate* item = nullptr;
            if (capturedOffer) {
                const auto found = std::find_if(capturedOffer->candidates.begin(), capturedOffer->candidates.end(),
                    [&itemRid, &baseRid](const Candidate& argRow) { return argRow.rid == itemRid && argRow.baseRid == baseRid; });
                if (found != capturedOffer->candidates.end()) {
                    item = &*found;
                }
            }
            if (capturedOffer && capturedOffer->acceptedMessageId && *capturedOffer->acceptedMessageId == argMessageId) {
                replay = true;
            } else if (!connection || activeChain != chainId || !activeConnection || *activeConnection != *connection || !capturedOffer ||
                capturedOffer->chainId != chainId || capturedOffer->connection != *connection || capturedOffer->session != argSession) {
                superseded = true;
            } else if (!capturedOffer->acceptedMessageId && capturedOffer->ownerRid == owner && capturedOffer->actorId == *actorId &&
                capturedOffer->characterId == *characterId && item) {
                capturedOffer->acceptedMessageId = argMessageId;
                ready = Pending{argMessageId, argSession, chainId, capturedOffer->npcName, capturedOffer->actorId, capturedOffer->nativeHandle,
                    capturedOffer->characterId, capturedOffer->connection, *item, std::move(argReceipt)};
            }
        }
        if (replay) {
            spdlog::info("pickup_item_replay message_id={}", argMessageId);
            return;
        }
        if (superseded) {
            spdlog::info("pickup_item_rejected message_id={} reason=superseded", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::CANCELLED, "superseded");
            }
            return;
        }
        if (!ready) {
            spdlog::info("pickup_item_rejected message_id={} reason=binding_mismatch", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
            }
            return;
        }
        schedule(std::move(*ready));
    }

    void PickupItem::schedule(Pending argPending) {
        // The API worker must not touch the reference. The task rechecks the captured chain first.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            finish(argPending, ActionReceipts::Outcome::FAILED, "helper_unavailable", false);
            return;
        }
        GameTask::add(tasks, [this, pending = std::move(argPending)]() { pickUp(pending); });
    }

    void PickupItem::pickUp(Pending argPending) {
        // Game thread. Every capture is read again, then one PickUpObject. Nothing is retried.
        const auto connection = ServerHandshake::get().pickupItemGeneration();
        bool superseded = false;
        {
            std::lock_guard lock(mutex);
            superseded = activeChain != argPending.chainId || activeConnection != argPending.connection || connection != argPending.connection;
        }
        if (!LoadEpoch::matches(argPending.session)) {
            finish(argPending, ActionReceipts::Outcome::UNKNOWN, "load", false);
            return;
        }
        if (superseded) {
            finish(argPending, ActionReceipts::Outcome::CANCELLED, "superseded", false);
            return;
        }
        auto* npc = RE::TESForm::LookupByID<RE::Actor>(argPending.actorId);
        Block block = Block::Unavailable;
        const auto opened = npc ? gate(*npc, argPending.session, argPending.characterId, block) : std::nullopt;
        if (!opened || opened->nativeHandle != argPending.nativeHandle) {
            finish(argPending, ActionReceipts::Outcome::REFUSED, block == Block::Ineligible ? "actor_not_eligible" : "actors_unavailable", false);
            return;
        }
        auto* item = liveRef(argPending.item.formId, argPending.item.nativeHandle, argPending.item.baseId);
        if (!item || !looseRef(*item)) {
            finish(argPending, ActionReceipts::Outcome::REFUSED, "item_absent", false);
            return;
        }
        if (!freeToTake(*item, *npc)) {
            finish(argPending, ActionReceipts::Outcome::REFUSED, "item_owned", false);
            return;
        }
        const float gap = ActorApproach::distance(npc, item);
        if (gap < 0.0f || !std::isfinite(gap) || gap > PICKUP_DISTANCE) {
            finish(argPending, ActionReceipts::Outcome::FAILED, "out_of_reach", false);
            return;
        }
        auto* base = item->GetBaseObject();
        const auto before = carried(*npc, base);
        if (!before) {
            finish(argPending, ActionReceipts::Outcome::UNKNOWN, "unobservable", false);
            return;
        }
        const auto count = std::max<std::int32_t>(1, item->extraList.GetCount());
        npc->PickUpObject(item, count, false, true);
        auto* npcAfter = RE::TESForm::LookupByID<RE::Actor>(argPending.actorId);
        if (npcAfter != npc || npc->GetHandle().native_handle() != argPending.nativeHandle) {
            finish(argPending, ActionReceipts::Outcome::UNKNOWN, "unobservable", false);
            return;
        }
        const auto after = carried(*npc, base);
        if (!after || *after <= *before) {
            finish(argPending, ActionReceipts::Outcome::UNKNOWN, "not_observed", false);
            return;
        }
        finish(argPending, ActionReceipts::Outcome::APPLIED, "item_picked_up", true);
    }

    void PickupItem::clear() {
        // A load drops the offer. A queued pickup sees the load and discards its own report.
        std::lock_guard lock(mutex);
        capturedOffer.reset();
        activeChain.clear();
        activeConnection.reset();
    }
}
