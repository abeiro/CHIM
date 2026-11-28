// Toast. The helper is CHIM_Helpers.Toast. It requests idle 0x0010528A and, if this action still
// owns the actor, idle 0x00103656. The gap follows the existing speaking window and can be cancelled.
// PlayIdle's return is logged as accepted or refused. It is never logged as the animation finishing.

#include "features/dialogue/Toast.h"
#include "skyrim/GameTask.h"
#include "features/dialogue/DirectorSceneActions.h"

#include "core/AgentRegistry.h"
#include "core/Uuid.h"
#include "features/connection/ServerHandshake.h"
#include "features/references/ReferenceResolver.h"
#include "features/speech/SpeakerManager.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/Papyrus.h"

#include <spdlog/spdlog.h>

#include <string_view>
#include <utility>

namespace chim {
    namespace {
        // Release only the engine's exact start idle, since other actions may animate this actor.
        bool ownsStartIdle(RE::Actor& actor) {
            const auto* process = actor.GetActorRuntimeData().currentProcess;
            const auto* idle = process && process->high ? process->high->currentProcessIdle : nullptr;
            return idle && idle->GetFormID() == Toast::START_IDLE;
        }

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

        // True when argActor is in a seat or moving into or out of one. Sleeping is not seated.
        // The donor activity gate hides Toast when the current action is sitting.
        bool seated(const RE::Actor& argActor) {
            const auto* state = argActor.AsActorState();
            if (!state) {
                return false;
            }
            switch (state->GetSitSleepState()) {
                case RE::SIT_SLEEP_STATE::kWantToSit:
                case RE::SIT_SLEEP_STATE::kWaitingForSitAnim:
                case RE::SIT_SLEEP_STATE::kIsSitting:
                case RE::SIT_SLEEP_STATE::kWantToStand:
                    return true;
                default:
                    return false;
            }
        }

        // True when the helper's reason is one this action understands.
        bool knownReason(const std::string& argReason) {
            return argReason == "dispatched" || argReason == "cancelled" || argReason == "idle_missing";
        }
    }

    Toast& Toast::get() {
        // One instance for the process. The offer and the pose are not saved.
        static Toast instance;
        return instance;
    }

    std::optional<Toast::Gate> Toast::gate(RE::Actor& argActor, const LoadSession& argSession, std::int64_t argCharacterId, Block& argBlock) {
        // Game thread. Ordinary NPCs and followers both qualify. The player does not. A package is not read.
        argBlock = Block::Unavailable;
        if (!ActorCondition::onMainThread() || !LoadEpoch::matches(argSession) || argActor.IsPlayerRef() || argActor.IsDeleted() ||
            argActor.IsDisabled() || !argActor.Is3DLoaded() || !argActor.GetParentCell() || !argActor.GetActorRuntimeData().currentProcess) {
            return std::nullopt;
        }
        const auto rid = ReferenceResolver::toRid(argActor.GetFormID());
        const auto agent = AgentRegistry::get().find(rid);
        const auto handle = argActor.GetHandle().native_handle();
        if (!agent || agent->state != Agent::State::MANAGED || agent->characterId <= 0 || agent->sessionId != argSession.sessionId ||
            (agent->actorHandle != 0 && agent->actorHandle != handle) || (argCharacterId != 0 && agent->characterId != argCharacterId)) {
            return std::nullopt;
        }
        if (seated(argActor)) {
            argBlock = Block::Seated;
            return std::nullopt;
        }
        argBlock = Block::Ineligible;
        const auto* state = argActor.AsActorState();
        if (!state || argActor.IsInCombat() || state->GetLifeState() != RE::ACTOR_LIFE_STATE::kAlive) {
            return std::nullopt;
        }
        switch (state->GetSitSleepState()) {
            case RE::SIT_SLEEP_STATE::kWantToSleep:
            case RE::SIT_SLEEP_STATE::kWaitingForSleepAnim:
            case RE::SIT_SLEEP_STATE::kIsSleeping:
            case RE::SIT_SLEEP_STATE::kWantToWake:
                return std::nullopt;
            default:
                break;
        }
        return Gate{agent->characterId, handle};
    }

    bool Toast::offer(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection) {
        // The flag is recorded only for the actor this line is speaking to. A later line replaces it.
        if (argChainId.empty() || argConnection == 0) {
            return false;
        }
        Block block = Block::Unavailable;
        const auto opened = gate(argActor, argSession, 0, block);
        if (!opened) {
            return false;
        }
        const auto owner = ReferenceResolver::toRid(argActor.GetFormID());
        std::lock_guard lock(mutex);
        const auto active = poses.find(argActor.GetFormID());
        if (active != poses.end() && active->second.helper && active->second.session == argSession &&
            active->second.nativeHandle == opened->nativeHandle) {
            return false;
        }
        capturedOffer = Offer{argSession, argChainId, owner, argActor.GetFormID(), opened->nativeHandle, opened->characterId, argConnection, std::nullopt};
        return true;
    }

    bool Toast::sceneEligible(RE::Actor& argActor, const LoadSession& argSession) {
        // Same gate as a direct offer, including a toast that is already playing. Nothing is recorded.
        if (!ActorCondition::onMainThread() || !LoadEpoch::matches(argSession)) {
            return false;
        }
        Block block = Block::Unavailable;
        const auto opened = gate(argActor, argSession, 0, block);
        if (!opened) {
            return false;
        }
        std::lock_guard lock(mutex);
        const auto active = poses.find(argActor.GetFormID());
        return active == poses.end() || !active->second.helper || active->second.session != argSession || active->second.nativeHandle != opened->nativeHandle;
    }

    bool Toast::runScene(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection,
        std::int64_t argMessageId) {
        // The scene ticket keeps the idles bound to this actor after the line, without the direct-line offer.
        if (!sceneEligible(argActor, argSession) || argChainId.empty() || argConnection == 0 || argMessageId <= 0 ||
            ServerHandshake::get().toastGeneration() != argConnection) {
            return false;
        }
        Block block = Block::Unavailable;
        const auto opened = gate(argActor, argSession, 0, block);
        if (!opened) {
            return false;
        }
        DirectorSceneActions::SceneTicket ticket;
        ticket.chainId = argChainId;
        ticket.action = ACTION;
        ticket.session = argSession;
        ticket.actorId = argActor.GetFormID();
        ticket.characterId = opened->characterId;
        ticket.connection = argConnection;
        DirectorSceneActions::remember(ticket);
        Pose pose;
        pose.messageId = argMessageId;
        pose.session = argSession;
        pose.chainId = argChainId;
        pose.ownerRid = ReferenceResolver::toRid(argActor.GetFormID());
        pose.actorId = argActor.GetFormID();
        pose.nativeHandle = opened->nativeHandle;
        pose.characterId = opened->characterId;
        pose.connection = argConnection;
        pose.token = Uuid::random();
        schedule(std::move(pose));
        return true;
    }

    void Toast::noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection) {
        // A new line marks a toast that belongs to another chain. The helper requests the release idle
        // only when that actor is still standing. No idle is claimed to have finished.
        std::vector<Pose> dropped;
        {
            std::lock_guard lock(mutex);
            activeChain = argChainId;
            activeConnection = argConnection;
            const bool same = capturedOffer && argConnection && capturedOffer->chainId == argChainId && capturedOffer->connection == *argConnection;
            if (!same) {
                capturedOffer.reset();
            }
            const char* stop = argChainId.empty() ? "cancelled" : "superseded";
            for (auto entry = poses.begin(); entry != poses.end();) {
                if (entry->second.chainId == argChainId && argConnection && entry->second.connection == *argConnection) {
                    ++entry;
                    continue;
                }
                if (!entry->second.helper) {
                    dropped.push_back(std::move(entry->second));
                    entry = poses.erase(entry);
                    continue;
                }
                if (entry->second.stopReason.empty()) {
                    entry->second.stopReason = stop;
                }
                ++entry;
            }
        }
        for (const auto& pose : dropped) {
            const char* reason = "cancelled";
            if (!LoadEpoch::matches(pose.session)) {
                reason = "load";
            } else if (!argChainId.empty()) {
                reason = "superseded";
            }
            spdlog::info("toast_cancelled message_id={} npc={:08X} reason={}", pose.messageId, pose.actorId, reason);
        }
    }

    void Toast::withdrawOffer(const std::string& argChainId) {
        // The line never left the plugin, so an action for it is not one we offered.
        std::lock_guard lock(mutex);
        if (capturedOffer && capturedOffer->chainId == argChainId) {
            capturedOffer.reset();
        }
    }

    void Toast::onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload) {
        // The action names the actor and the chain the direct line captured. It names no target.
        // action_receipt on this message is ignored. This slice does not post one.
        if (argPayload.contains("action_receipt")) {
            spdlog::info("toast_receipt_not_sent message_id={} reason=not_in_slice", argMessageId);
        }
        const auto result = argPayload.value("result", nlohmann::json::object());
        const auto requestId = text(argPayload, "origin_request_id");
        const auto chainId = text(argPayload, "chain_id");
        const auto owner = text(result, "owner_rid");
        const auto characterId = integer(result, "character_id");
        const auto actorId = ReferenceResolver::parseRid(owner);
        const auto connection = ServerHandshake::get().toastGeneration();
        const bool bound = !requestId.empty() && !chainId.empty() && actorId && characterId && *characterId > 0;
        if (!bound) {
            spdlog::info("toast_rejected message_id={} reason=binding_mismatch", argMessageId);
            return;
        }
        std::optional<Pose> ready;
        bool replay = false;
        bool superseded = false;
        bool mismatch = false;
        {
            std::lock_guard lock(mutex);
            if (capturedOffer && capturedOffer->acceptedMessageId && *capturedOffer->acceptedMessageId == argMessageId) {
                replay = true;
            } else if (!connection || activeChain != chainId || !activeConnection || *activeConnection != *connection || !capturedOffer ||
                capturedOffer->chainId != chainId || capturedOffer->connection != *connection || capturedOffer->session != argSession) {
                superseded = true;
            } else if (capturedOffer->acceptedMessageId || capturedOffer->ownerRid != owner || capturedOffer->actorId != *actorId ||
                capturedOffer->characterId != *characterId) {
                mismatch = true;
            } else {
                capturedOffer->acceptedMessageId = argMessageId;
                ready = Pose{};
                ready->messageId = argMessageId;
                ready->session = argSession;
                ready->chainId = chainId;
                ready->ownerRid = owner;
                ready->actorId = capturedOffer->actorId;
                ready->nativeHandle = capturedOffer->nativeHandle;
                ready->characterId = capturedOffer->characterId;
                ready->connection = capturedOffer->connection;
                ready->token = Uuid::random();
            }
        }
        if (replay) {
            spdlog::info("toast_replay message_id={}", argMessageId);
            return;
        }
        if (superseded) {
            spdlog::info("toast_rejected message_id={} reason=superseded", argMessageId);
            return;
        }
        if (mismatch || !ready) {
            spdlog::info("toast_rejected message_id={} reason=binding_mismatch", argMessageId);
            return;
        }
        schedule(std::move(*ready));
    }

    void Toast::schedule(Pose argPose) {
        // The API worker must not touch the actor. The task rechecks the captured chain before either idle.
        const auto actorId = argPose.actorId;
        const auto token = argPose.token;
        const auto messageId = argPose.messageId;
        std::optional<Pose> replaced;
        bool superseded = false;
        bool busy = false;
        {
            std::lock_guard lock(mutex);
            const bool scene = DirectorSceneActions::holds(argPose.chainId, argPose.connection, argPose.actorId, argPose.characterId, argPose.session);
            superseded = !scene && (activeChain != argPose.chainId || activeConnection != argPose.connection);
            if (!superseded) {
                const auto found = poses.find(actorId);
                busy = found != poses.end() && found->second.helper && found->second.session == argPose.session &&
                    found->second.nativeHandle == argPose.nativeHandle;
                if (!busy && found != poses.end()) {
                    replaced = std::move(found->second);
                }
                if (!busy) {
                    poses.insert_or_assign(actorId, std::move(argPose));
                }
            }
        }
        if (superseded) {
            spdlog::info("toast_rejected message_id={} reason=superseded", messageId);
            return;
        }
        if (busy) {
            spdlog::info("toast_rejected message_id={} reason=toast_already_running", messageId);
            return;
        }
        if (replaced) {
            // The new pose is the one in the map. The earlier helper sees that its token is gone and stops.
            spdlog::info("toast_cancelled message_id={} npc={:08X} reason=replaced", replaced->messageId, replaced->actorId);
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            std::lock_guard lock(mutex);
            const auto found = poses.find(actorId);
            if (found != poses.end() && found->second.token == token) {
                poses.erase(found);
            }
            spdlog::info("toast_rejected message_id={} reason=helper_unavailable", messageId);
            return;
        }
        GameTask::add(tasks, [this, actorId, token]() {
            Pose pending;
            {
                std::lock_guard lock(mutex);
                const auto found = poses.find(actorId);
                if (found == poses.end() || found->second.token != token) {
                    return;
                }
                pending = found->second;
            }
            start(pending);
        });
    }

    void Toast::start(const Pose& argPending) {
        // Game thread. The helper requests the idles. Returning from PlayIdle later is not completion.
        Pose mine;
        bool superseded = false;
        const auto connection = ServerHandshake::get().toastGeneration();
        {
            std::lock_guard lock(mutex);
            const auto found = poses.find(argPending.actorId);
            if (found == poses.end() || found->second.token != argPending.token) {
                return;
            }
            const bool scene = connection && connection == argPending.connection &&
                DirectorSceneActions::holds(argPending.chainId, argPending.connection, argPending.actorId, argPending.characterId, argPending.session);
            superseded = !found->second.stopReason.empty() || (!scene && (activeChain != argPending.chainId || activeConnection != argPending.connection ||
                connection != argPending.connection));
            if (superseded) {
                mine = std::move(found->second);
                poses.erase(found);
            } else {
                mine = found->second;
            }
        }
        if (superseded) {
            const char* reason = !mine.stopReason.empty() ? mine.stopReason.c_str() : "superseded";
            spdlog::info("toast_cancelled message_id={} npc={:08X} reason={}", mine.messageId, mine.actorId, reason);
            return;
        }
        if (!LoadEpoch::matches(argPending.session)) {
            std::lock_guard lock(mutex);
            const auto found = poses.find(argPending.actorId);
            if (found != poses.end() && found->second.token == argPending.token) {
                poses.erase(found);
            }
            spdlog::info("toast_cancelled message_id={} npc={:08X} reason=load", argPending.messageId, argPending.actorId);
            return;
        }
        auto* npc = RE::TESForm::LookupByID<RE::Actor>(argPending.actorId);
        Block block = Block::Unavailable;
        const auto opened = npc ? gate(*npc, argPending.session, argPending.characterId, block) : std::nullopt;
        if (!opened || opened->nativeHandle != argPending.nativeHandle) {
            {
                std::lock_guard lock(mutex);
                const auto found = poses.find(argPending.actorId);
                if (found != poses.end() && found->second.token == argPending.token) {
                    poses.erase(found);
                }
            }
            const char* reason = "actors_unavailable";
            if (block == Block::Seated) {
                reason = "seated";
            } else if (block == Block::Ineligible) {
                reason = "actor_not_eligible";
            }
            spdlog::info("toast_rejected message_id={} npc={:08X} reason={}", argPending.messageId, argPending.actorId, reason);
            return;
        }
        {
            std::lock_guard lock(mutex);
            const auto found = poses.find(argPending.actorId);
            if (found == poses.end() || found->second.token != argPending.token || !found->second.stopReason.empty()) {
                return;
            }
            found->second.helper = true;
        }
        if (Papyrus::toast(npc, argPending.token)) {
            // Queued only. The helper has not requested an idle yet, and a later request is not completion.
            spdlog::info("toast_requested message_id={} npc={:08X} idle={:08X} completion=false", argPending.messageId, argPending.actorId, START_IDLE);
            return;
        }
        {
            std::lock_guard lock(mutex);
            const auto found = poses.find(argPending.actorId);
            if (found != poses.end() && found->second.token == argPending.token) {
                poses.erase(found);
            }
        }
        spdlog::info("toast_rejected message_id={} reason=helper_unavailable", argPending.messageId);
    }

    bool Toast::isCurrent(RE::Actor* actor, const std::string& token) {
        // An invalidated line, a lost connection, a new handle or a seat ends the wait before the release idle.
        if (!ActorCondition::onMainThread() || !actor || token.empty()) {
            return false;
        }
        const auto connection = ServerHandshake::get().toastGeneration();
        std::lock_guard lock(mutex);
        const auto found = poses.find(actor->GetFormID());
        if (found == poses.end()) {
            return false;
        }
        const auto& pose = found->second;
        Block block = Block::Unavailable;
        const auto current = gate(*actor, pose.session, pose.characterId, block);
        const bool scene = connection && connection == pose.connection &&
            DirectorSceneActions::holds(pose.chainId, pose.connection, pose.actorId, pose.characterId, pose.session);
        return pose.stopReason.empty() && pose.token == token && current && pose.nativeHandle == current->nativeHandle &&
            (scene || pose.chainId == activeChain) && connection == pose.connection && pose.currentIdle != RELEASE_IDLE;
    }

    bool Toast::mayRelease(RE::Actor* actor, const std::string& token) {
        // The release idle follows the speaking window. One quiet read is not enough: sentences in one
        // reply leave a short gap. The cap only lets the helper ask for the second idle. It does not
        // mean either idle finished.
        if (!isCurrent(actor, token) || !ownsStartIdle(*actor)) {
            return false;
        }
        const bool speaking = SpeakerManager::get().activeSpeaker() == actor->GetFormID();
        std::lock_guard lock(mutex);
        const auto found = poses.find(actor->GetFormID());
        if (found == poses.end() || found->second.token != token || !found->second.stopReason.empty() || found->second.currentIdle != START_IDLE) {
            return false;
        }
        auto& pose = found->second;
        if (pose.notedAt.time_since_epoch().count() != 0 && std::chrono::steady_clock::now() - pose.notedAt >= MAX_RELEASE_WAIT) {
            return true;
        }
        if (speaking) {
            pose.quietPolls = 0;
            return false;
        }
        if (pose.quietPolls < 2) {
            ++pose.quietPolls;
        }
        return pose.quietPolls >= 2;
    }

    bool Toast::stopOwned(RE::Actor* actor, const std::string& token) {
        // A cancelled toast may still request the release idle when the same standing actor is loaded.
        // Sitting, death and a changed handle do not get that request.
        if (!ActorCondition::onMainThread() || !actor || token.empty() || !ownsStartIdle(*actor)) {
            return false;
        }
        const auto connection = ServerHandshake::get().toastGeneration();
        std::lock_guard lock(mutex);
        const auto found = poses.find(actor->GetFormID());
        if (found == poses.end()) {
            return false;
        }
        const auto& pose = found->second;
        Block block = Block::Unavailable;
        const auto current = gate(*actor, pose.session, pose.characterId, block);
        const bool scene = connection && connection == pose.connection &&
            DirectorSceneActions::holds(pose.chainId, pose.connection, pose.actorId, pose.characterId, pose.session);
        const bool chainEnded = !scene && (connection != pose.connection || pose.chainId != activeChain);
        return pose.token == token && current && pose.nativeHandle == current->nativeHandle && pose.currentIdle == START_IDLE &&
            (!pose.stopReason.empty() || chainEnded);
    }

    bool Toast::noteIdle(RE::Actor* actor, const std::string& token, RE::FormID idleId, bool accepted) {
        // Records which idle this toast last asked for. accepted is PlayIdle's return and nothing more.
        if (!ActorCondition::onMainThread() || !actor || token.empty() || (idleId != START_IDLE && idleId != RELEASE_IDLE)) {
            return false;
        }
        std::lock_guard lock(mutex);
        const auto found = poses.find(actor->GetFormID());
        if (found == poses.end() || found->second.token != token || found->second.nativeHandle != actor->GetHandle().native_handle() ||
            !LoadEpoch::matches(found->second.session)) {
            return false;
        }
        auto& pose = found->second;
        if (idleId == START_IDLE && pose.currentIdle != 0) {
            return false;
        }
        if (idleId == RELEASE_IDLE && pose.currentIdle != START_IDLE) {
            return false;
        }
        spdlog::info("toast_idle_requested message_id={} npc={:08X} idle={:08X} accepted={} completion=false", pose.messageId, pose.actorId, idleId, accepted);
        if (!accepted) {
            return false;
        }
        pose.currentIdle = idleId;
        if (idleId == START_IDLE) {
            pose.notedAt = std::chrono::steady_clock::now();
            pose.quietPolls = 0;
        }
        return true;
    }

    void Toast::onResult(RE::Actor* actor, const std::string& token, const std::string& reason) {
        // Game thread. dispatched means both PlayIdle calls were issued for this token. It does not mean
        // the actor performed either idle. cancelled means the release was not part of a finished toast.
        if (!ActorCondition::onMainThread() || !knownReason(reason) || token.empty()) {
            spdlog::info("toast_result_ignored reason=unrecognized");
            return;
        }
        std::optional<Pose> pose;
        {
            std::lock_guard lock(mutex);
            for (auto entry = poses.begin(); entry != poses.end(); ++entry) {
                if (entry->second.token != token) {
                    continue;
                }
                if (actor && (entry->second.actorId != actor->GetFormID() || entry->second.nativeHandle != actor->GetHandle().native_handle())) {
                    spdlog::info("toast_result_ignored message_id={} reason=actor", entry->second.messageId);
                    return;
                }
                pose = std::move(entry->second);
                poses.erase(entry);
                break;
            }
        }
        if (!pose) {
            spdlog::info("toast_result_ignored reason=no_pose");
            return;
        }
        if (!LoadEpoch::matches(pose->session)) {
            spdlog::info("toast_cancelled message_id={} npc={:08X} reason=load", pose->messageId, pose->actorId);
            return;
        }
        if (reason == "idle_missing") {
            spdlog::info("toast_rejected message_id={} npc={:08X} reason=idle_missing", pose->messageId, pose->actorId);
            return;
        }
        if (reason == "cancelled") {
            const char* why = "cancelled";
            if (!pose->stopReason.empty()) {
                why = pose->stopReason.c_str();
            } else if (actor && seated(*actor)) {
                why = "seated";
            }
            spdlog::info("toast_cancelled message_id={} npc={:08X} reason={} idle={:08X}", pose->messageId, pose->actorId, why, pose->currentIdle);
            return;
        }
        spdlog::info("toast_requests_issued message_id={} npc={:08X} start={:08X} release={:08X} completion=false", pose->messageId, pose->actorId, START_IDLE,
            RELEASE_IDLE);
    }

    void Toast::onActorLost(RE::FormID argActorId) {
        // Death or bleedout ends the gap. The helper does not report a finished toast afterwards.
        std::optional<Pose> dropped;
        {
            std::lock_guard lock(mutex);
            const auto found = poses.find(argActorId);
            if (found == poses.end()) {
                return;
            }
            if (!found->second.helper) {
                dropped = std::move(found->second);
                poses.erase(found);
            } else if (found->second.stopReason.empty()) {
                found->second.stopReason = "interrupted";
            }
        }
        if (dropped) {
            spdlog::info("toast_cancelled message_id={} npc={:08X} reason=interrupted", dropped->messageId, dropped->actorId);
        }
    }

    void Toast::clear() {
        // A load drops every toast locally. Idles are not requested on the actors of the new game.
        std::vector<Pose> dropped;
        {
            std::lock_guard lock(mutex);
            capturedOffer.reset();
            activeChain.clear();
            activeConnection.reset();
            for (auto& entry : poses) {
                dropped.push_back(std::move(entry.second));
            }
            poses.clear();
        }
        for (const auto& pose : dropped) {
            spdlog::info("toast_cancelled message_id={} npc={:08X} reason=load", pose.messageId, pose.actorId);
        }
    }
}
