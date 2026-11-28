// NPC registration. See NpcRegistration.h.

#include "features/npcs/NpcRegistration.h"
#include "skyrim/GameTask.h"

#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "features/npcs/NpcActivation.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "features/speech/VanillaVoiceMute.h"
#include "net/ApiClient.h"
#include "net/ServerSocket.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <format>
#include <string>
#include <thread>
#include <unordered_set>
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
        // Rids whose "excluded" refusal was already followed by one new npc.add in excludedRetrySession.
        // Game thread only; one entry per placed NPC met, cleared with the session.
        std::unordered_set<std::string> excludedRetries;
        std::string                     excludedRetrySession;
        // Set by the worker when it queues periodicCheck and cleared by the task, so a stalled game
        // thread never gets a pile of them.
        std::atomic<bool> checkQueued = false;

        // The actor's display name as npc.add sends it.
        std::string displayName(RE::Actor* argActor) {
            const char* name = argActor->GetDisplayFullName();
            return name ? Text::limit(name, NpcRegistration::MAX_NAME_LENGTH) : std::string();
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
        if (argActor->IsPlayerRef() || argActor->IsDead() || !allowsDiscovery(argActor)) {
            return;
        }
        if (const auto known = AgentRegistry::get().find(ReferenceResolver::toRid(argActor->GetFormID())); known && !mayRetryExcluded(*known, argActor)) {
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
        // only the field reads. Until a session is ready (during a load), a new NPC stays UNSENT and
        // sendUnfinished() sends it once the session started.
        auto agent = readActor(argActor, false);
        if (agent && SaveState::isTimelineReady()) {
            agent->gamets = SaveState::currentGamets();
        }
        if (agent && remember(*agent) && SaveState::isTimelineReady()) {
            send(*agent);
            return;
        }
        if (agent && SaveState::isTimelineReady()) {
            retryExcluded(argActor, agent->rid);
        }
    }

    void NpcRegistration::scanLoadedActors() {
        // The session's saved choices are read once, after the plugin manifest the ready handler queued
        // first. A list holding an Always enabled NPC scans again, so one the [Npcs] policy skipped is found.
        // highActorHandles lists the actors the game fully processes, those near the player.
        // Resolving a handle gives a counted pointer, which keeps the actor alive while it is read.
        NpcActivation::requestList(scanLoadedActors);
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
                GameTask::add(tasks, []() {
                    periodicCheck();
                    checkQueued = false;
                });
            }
        }).detach();
    }

    void NpcRegistration::clearPending() {
        // Handles of the previous game must not be resolved in the next one.
        pendingActors.clear();
        excludedRetries.clear();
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
        // Waiting actors first, so an NPC registered here is not also seen as renamed.
        registerSettled();
        checkRenames();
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
        // after registration). A plugin actor keeps its rid, so its name is updated and npc.add is
        // sent again with previous_name. A run-time (FF) rid with another name may be a new actor
        // reusing the FormID, so it goes through registerActor, which replaces it.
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
                send(*agent, *previous);
            }
        }
    }

    void NpcRegistration::onResult(const nlohmann::json& argData) {
        // Socket thread. 1. The echoed request_id must be a UUID and the echoed session_id the ready
        // session; a result of an earlier load, or from a server that does not echo both, is dropped
        // before any registry write.
        // 2. The registry compares session_id and request_id with the agent's last npc.add under its
        // lock, so a load that starts meanwhile, an older attempt for this rid or the request of an
        // earlier actor that used the same FF rid changes nothing.
        // The result carries the rid exactly as the registry stores it (8 uppercase digits).
        const auto npc = argData.find("npc");
        if (npc == argData.end() || !npc->is_object()) {
            spdlog::warn("npc_result_ignored reason=no_npc_object");
            return;
        }
        const auto rid = text(*npc, "rid");
        const auto requestId = text(argData, REQUEST_FIELD);
        if (!Uuid::isValid(requestId)) {
            spdlog::warn("npc_result_ignored rid={} reason=no_request_id request_id={}", rid, requestId);
            return;
        }
        const auto sessionId = text(argData, SESSION_FIELD);
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!session || session->sessionId != sessionId) {
            spdlog::info("npc_result_ignored rid={} reason=other_session session_id={} request_id={}", rid, sessionId, requestId);
            return;
        }
        // 3. The activation and the connection this result arrived on are stored with the state in one
        // step. onResult runs on the socket thread between the connection's publication and withdrawal,
        // so the epoch read here is the one of the connection that carried the result.
        auto&       registry = AgentRegistry::get();
        const auto  status = text(argData, "status");
        AgentResult result;
        result.active = npc->value("active", false);
        result.activationReason = text(*npc, "activation_reason");
        result.connectionEpoch = ServerSocket::get().connectionEpoch();
        if (status == "managed") {
            const auto id = npc->find("character_id");
            result.state = Agent::State::MANAGED;
            result.characterId = id != npc->end() && id->is_number_integer() ? id->get<std::int64_t>() : 0;
            result.managedBy = text(*npc, "managed_by");
            if (!registry.setResult(rid, sessionId, requestId, result)) {
                spdlog::info("npc_result_ignored rid={} reason=not_last_request request_id={}", rid, requestId);
                return;
            }
            spdlog::info("npc_managed rid={} character_id={} created={} request_id={}", rid, result.characterId, npc->value("created", false), requestId);
            reportActivation(*npc, rid, *session, requestId);
        } else if (status == "rejected") {
            result.reason = text(argData, "reason");
            if (!registry.setResult(rid, sessionId, requestId, result)) {
                spdlog::info("npc_result_ignored rid={} reason=not_last_request request_id={}", rid, requestId);
                return;
            }
            reportActivation(*npc, rid, *session, requestId);
            // received_plugin is what the DLL sent; reported_plugin is the manifest owner of the rid.
            spdlog::warn("npc_rejected rid={} reason={} received_plugin={} reported_plugin={}", rid, result.reason, text(*npc, "received_plugin"),
                text(*npc, "reported_plugin"));
        } else if (status == "failed") {
            // A server error is a known outcome, but the write may have been partly applied, so it is
            // not sent again automatically; a manual activation sends a new request. It never counts as
            // an activation, whatever the result carries.
            result.reason = FAILED_REASON;
            result.active = false;
            if (registry.setResult(rid, sessionId, requestId, result)) {
                spdlog::warn("npc_registration_failed rid={} request_id={}", rid, requestId);
            } else {
                spdlog::info("npc_result_ignored rid={} reason=not_last_request request_id={}", rid, requestId);
            }
        } else {
            spdlog::warn("npc_result_ignored rid={} reason=unknown_status status={} request_id={}", rid, status, requestId);
        }
    }

    void NpcRegistration::sendUnfinished() {
        // A SENT request of this session may already have been applied, so its outcome is left to its
        // own result or to a manual activation. One of an earlier session (a load that did not clear the
        // registry) never registered the NPC in this one. Nothing is sent before a session is ready.
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!session) {
            return;
        }
        auto& registry = AgentRegistry::get();
        for (const auto& agent : registry.withState(Agent::State::UNSENT)) {
            send(agent, agent.previousName);
        }
        for (const auto& agent : registry.withState(Agent::State::SENT)) {
            if (agent.sessionId != session->sessionId) {
                send(agent, agent.previousName);
            }
        }
    }

    void NpcRegistration::activateManually(RE::Actor* argActor) {
        // Any kind of actor may be activated by hand (the [Npcs] race policy only filters automatic
        // registration). The request is sent even for an NPC already registered: "manual" makes the
        // server activate it, also on a repeat.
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
        if (!SaveState::isTimelineReady()) {
            RE::DebugNotification("CHIM is not connected to a game session yet.", nullptr, false);
            return;
        }
        // A rename whose request never reached the server is still carried by this one.
        const auto known = registry.find(agent->rid);
        if (!send(*agent, known ? known->previousName : std::string())) {
            RE::DebugNotification(std::format("CHIM: could not send the activation of {}. Try again.", agent->name).c_str(), nullptr, false);
            return;
        }
        RE::DebugNotification(std::format("CHIM: activating {}...", agent->name).c_str(), nullptr, false);
    }

    void NpcRegistration::reportActivation(const nlohmann::json& argNpc, const std::string& argRid, const LoadSession& argSession, const std::string& argRequestId) {
        // Socket thread: onResult already stored the activation with the state; only a manual request
        // is answered on screen, from the game thread. The task checks again, as a later attempt or a
        // new actor on this FF rid may replace the request before it runs; attempts are only started
        // on the game thread, so the check holds while the notice is shown.
        const auto active = argNpc.value("active", false);
        const auto reason = text(argNpc, "activation_reason");
        spdlog::info("npc_activation rid={} active={} reason={} request_id={}", argRid, active, reason, argRequestId);
        const auto agent = AgentRegistry::get().findRequest(argRid, argSession.sessionId, argRequestId);
        const auto* tasks = SKSE::GetTaskInterface();
        if (!agent || agent->activation != MANUAL_ACTIVATION || !tasks) {
            return;
        }
        GameTask::add(tasks, [argRid, argSession, argRequestId, active, reason]() {
            const auto current = AgentRegistry::get().findRequest(argRid, argSession.sessionId, argRequestId);
            if (!LoadEpoch::matches(argSession) || !current || current->activation != MANUAL_ACTIVATION) {
                spdlog::info("npc_activation_notice_dropped rid={} request_id={}", argRid, argRequestId);
                return;
            }
            const auto message =
                active ? std::format("CHIM: {} is now AI-driven.", current->name) : std::format("CHIM: {} was not activated ({}).", current->name, reason);
            RE::DebugNotification(message.c_str(), nullptr, false);
        });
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
        if (!base || (!runtime && plugin.empty()) || !name || !*name || (!argAnyKind && !allowsDiscovery(argActor))) {
            return std::nullopt;
        }

        Agent agent;
        agent.rid = ReferenceResolver::toRid(formId);
        agent.actorHandle = argActor->GetHandle().native_handle();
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
        if (const auto* voice = VanillaVoiceMute::originalVoice(base)) {
            // The base's own voice, also while an AI line keeps it silent. Lowercase editor ID, as the previous CHIM plugin sent it; the server uses it as the TTS voice.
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

    bool NpcRegistration::allowsDiscovery(RE::Actor* argActor) {
        // The saved choice comes first; an actor without one follows the [Npcs] policy exactly as before.
        // A choice whose change is on its way, or ended without a known outcome, waits for the read that settles it.
        const auto saved = NpcActivation::savedFor(argActor);
        if (saved.uncertain || saved.value == NpcActivation::Preference::EXCLUDED) {
            return false;
        }
        return saved.value == NpcActivation::Preference::ALWAYS || isAllowedKind(argActor);
    }

    bool NpcRegistration::allowsListener(RE::Actor* argActor) {
        // Only Automatic keeps the [Npcs] policy path. Always enabled, whatever the actor's kind, needs the
        // server's approval on the live connection, as readiness() reports it.
        const auto saved = NpcActivation::savedFor(argActor);
        if (saved.uncertain || saved.value == NpcActivation::Preference::EXCLUDED) {
            return false;
        }
        if (saved.value == NpcActivation::Preference::ALWAYS) {
            return readiness(argActor).ready;
        }
        return isAllowedKind(argActor);
    }

    bool NpcRegistration::mayRetryExcluded(const Agent& argKnown, RE::Actor* argActor) {
        // Only a definite "excluded" refusal of this session, for a placed NPC whose choice this session read
        // or saved as no longer Excluded and certain, and only once per session. A SENT attempt, a failure or
        // any other refusal keeps its outcome.
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!session || argKnown.state != Agent::State::REJECTED || argKnown.reason != EXCLUDED_REASON || argKnown.sessionId != session->sessionId ||
            ReferenceResolver::isRuntimeForm(argActor->GetFormID()) || argKnown.rid != ReferenceResolver::toRid(argActor->GetFormID())) {
            return false;
        }
        if (excludedRetrySession == session->sessionId && excludedRetries.contains(argKnown.rid)) {
            return false;
        }
        const auto saved = NpcActivation::savedFor(argActor);
        return saved.known && !saved.uncertain && saved.value != NpcActivation::Preference::EXCLUDED && allowsDiscovery(argActor);
    }

    void NpcRegistration::retryExcluded(RE::Actor* argActor, const std::string& argRid) {
        // The new attempt gets a new request_id from send(), so the refused one, or any reply to it, can no
        // longer change the agent; readiness() still puts an Excluded or uncertain choice first.
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        auto&      registry = AgentRegistry::get();
        const auto known = registry.find(argRid);
        if (!session || !known || !mayRetryExcluded(*known, argActor) || !registry.markUnsent(known->rid, known->sessionId, known->requestId)) {
            return;
        }
        if (excludedRetrySession != session->sessionId) {
            excludedRetries.clear();
            excludedRetrySession = session->sessionId;
        }
        excludedRetries.insert(known->rid);
        spdlog::info("npc_activation_retry_excluded rid={} request_id={}", known->rid, known->requestId);
        send(*known, known->previousName);
    }

    void NpcRegistration::refreshRegistration(RE::Actor* argActor) {
        // 1. Only an actor the plugin would register now, in a ready session, is sent; readActor applies
        // the new saved choice. 2. A new actor goes through registerActor. 3. A known one gets a new request
        // only when its last attempt never left, was answered managed but inactive in this session, or was a
        // definite "excluded" refusal (retryExcluded). A SENT attempt may still be applied and a "failed" one
        // may have been partly written, so neither, nor any other refusal, is replayed; Numpad 3 still can.
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        const auto agent = readActor(argActor, false);
        if (!session || !agent) {
            return;
        }
        auto&      registry = AgentRegistry::get();
        const auto known = registry.find(agent->rid);
        if (!known) {
            registerActor(argActor);
            return;
        }
        if (mayRetryExcluded(*known, argActor)) {
            retryExcluded(argActor, known->rid);
            return;
        }
        const bool inactive = known->sessionId == session->sessionId && known->state == Agent::State::MANAGED && !known->active;
        if (known->state != Agent::State::UNSENT && !inactive) {
            spdlog::info("npc_activation_refresh_skipped rid={} state={} active={} reason={}", known->rid, static_cast<int>(known->state), known->active,
                known->reason);
            return;
        }
        if (known->state != Agent::State::UNSENT && !registry.markUnsent(known->rid, known->sessionId, known->requestId)) {
            return;
        }
        send(*known, known->previousName);
    }

    NpcReadiness NpcRegistration::readiness(RE::Actor* argActor) {
        // Game thread. The checks go from the game to the actor to the server answer, and the first
        // that fails is the reason reported. The agent is one locked registry copy, so its state,
        // activation and connection always belong to the same answer.
        // A refusal or failure is reported even while disconnected, as it is the server's known outcome;
        // a pending or approved request needs the socket that carries its result to still be open.
        NpcReadiness readiness;
        const auto   session = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!session) {
            return readiness;
        }
        readiness.session = *session;
        if (!argActor || argActor->IsPlayerRef() || argActor->IsDead() || argActor->IsDeleted() || argActor->IsDisabled() || !argActor->Is3DLoaded()) {
            readiness.reason = NpcReadiness::Reason::ACTOR_UNAVAILABLE;
            return readiness;
        }
        readiness.rid = ReferenceResolver::toRid(argActor->GetFormID());
        readiness.actorHandle = argActor->GetHandle().native_handle();
        // The saved choice overrides any registration answer, also one that arrives after it was made.
        if (const auto key = NpcActivation::keyOf(argActor)) {
            readiness.preferenceKey = key->key;
            const auto saved = NpcActivation::savedFor(key->key);
            if (saved.uncertain || saved.value == NpcActivation::Preference::EXCLUDED) {
                readiness.reason = saved.uncertain ? NpcReadiness::Reason::PREFERENCE_UNKNOWN : NpcReadiness::Reason::EXCLUDED;
                return readiness;
            }
        }
        const auto agent = AgentRegistry::get().find(readiness.rid);
        if (!agent) {
            readiness.reason = NpcReadiness::Reason::NOT_REGISTERED;
            return readiness;
        }
        // A plugin rid is always the same character, even when the game rebuilds its reference with a
        // new handle; only a run-time (FF) rid is given to another actor, which the handle tells apart.
        if (ReferenceResolver::isRuntimeForm(argActor->GetFormID()) && (agent->actorHandle == 0 || agent->actorHandle != readiness.actorHandle)) {
            readiness.reason = NpcReadiness::Reason::OTHER_ACTOR;
            return readiness;
        }
        readiness.requestId = agent->requestId;
        if (agent->state == Agent::State::UNSENT) {
            readiness.reason = NpcReadiness::Reason::NOT_SENT;
            return readiness;
        }
        if (agent->sessionId != session->sessionId) {
            readiness.reason = NpcReadiness::Reason::OTHER_SESSION;
            return readiness;
        }
        if (agent->state == Agent::State::REJECTED) {
            readiness.reason = agent->reason == FAILED_REASON ? NpcReadiness::Reason::FAILED : NpcReadiness::Reason::REFUSED;
            readiness.detail = agent->reason;
            return readiness;
        }

        // The client_id is read before the epoch: it is cleared before a connection is withdrawn, so a
        // matching epoch read afterwards is still the welcomed connection. The server pushes a result
        // to every open client, so only a request queued on the live connection can be confirmed on it.
        const auto& socket = ServerSocket::get();
        if (socket.clientId().empty()) {
            readiness.reason = NpcReadiness::Reason::DISCONNECTED;
            return readiness;
        }
        const auto liveConnection = socket.connectionEpoch();
        const auto requestedHere = agent->requestConnection != 0 && agent->requestConnection == liveConnection;
        if (agent->state == Agent::State::SENT) {
            // An attempt of an earlier connection is never sent again; its result cannot be confirmed.
            readiness.reason = requestedHere ? NpcReadiness::Reason::WAITING : NpcReadiness::Reason::UNCONFIRMED;
            return readiness;
        }
        readiness.characterId = agent->characterId;
        readiness.connectionEpoch = agent->resultConnection;
        if (agent->characterId <= 0) {
            readiness.reason = NpcReadiness::Reason::INVALID_CHARACTER;
        } else if (!agent->active) {
            readiness.reason = NpcReadiness::Reason::NOT_ACTIVE;
            readiness.detail = agent->activationReason;
        } else if (!requestedHere || agent->resultConnection != agent->requestConnection) {
            // The server may have restarted while the link was down; nothing asks it again here.
            readiness.reason = NpcReadiness::Reason::UNCONFIRMED;
        } else {
            readiness.reason = NpcReadiness::Reason::READY;
            readiness.ready = true;
        }
        return readiness;
    }

    bool NpcRegistration::isStillReady(const NpcReadiness& argReadiness) {
        // Any thread: the load session first, then one locked copy of the agent while the same request
        // is still its last, then the connection. Every field must still be the one that was ready, so
        // a later load, attempt, answer or reconnection ends it. An actor that takes over the rid
        // replaces the agent, and with it the request, so findRequest no longer matches. The client_id
        // is read before the epoch, as in readiness(), so the moment between its withdrawal and the
        // epoch change already counts as disconnected.
        if (!argReadiness.ready || !LoadEpoch::matches(argReadiness.session)) {
            return false;
        }
        // A saved choice made since then that excludes the NPC, or leaves it uncertain, ends it too.
        if (!argReadiness.preferenceKey.empty()) {
            const auto saved = NpcActivation::savedFor(argReadiness.preferenceKey);
            if (saved.uncertain || saved.value == NpcActivation::Preference::EXCLUDED) {
                return false;
            }
        }
        const auto agent = AgentRegistry::get().findRequest(argReadiness.rid, argReadiness.session.sessionId, argReadiness.requestId);
        return agent && agent->state == Agent::State::MANAGED && agent->active && agent->characterId > 0 &&
            agent->characterId == argReadiness.characterId && agent->requestConnection == argReadiness.connectionEpoch &&
            agent->resultConnection == argReadiness.connectionEpoch && !ServerSocket::get().clientId().empty() &&
            argReadiness.connectionEpoch == ServerSocket::get().connectionEpoch();
    }

    std::string_view NpcRegistration::reasonName(NpcReadiness::Reason argReason) {
        // Stable names for logs; every reason has one.
        switch (argReason) {
            case NpcReadiness::Reason::READY:
                return "ready";
            case NpcReadiness::Reason::GAME_NOT_READY:
                return "game_not_ready";
            case NpcReadiness::Reason::ACTOR_UNAVAILABLE:
                return "actor_unavailable";
            case NpcReadiness::Reason::NOT_REGISTERED:
                return "not_registered";
            case NpcReadiness::Reason::OTHER_ACTOR:
                return "other_actor";
            case NpcReadiness::Reason::OTHER_SESSION:
                return "other_session";
            case NpcReadiness::Reason::NOT_SENT:
                return "not_sent";
            case NpcReadiness::Reason::WAITING:
                return "waiting";
            case NpcReadiness::Reason::DISCONNECTED:
                return "disconnected";
            case NpcReadiness::Reason::UNCONFIRMED:
                return "unconfirmed";
            case NpcReadiness::Reason::REFUSED:
                return "refused";
            case NpcReadiness::Reason::FAILED:
                return "failed";
            case NpcReadiness::Reason::NOT_ACTIVE:
                return "not_active";
            case NpcReadiness::Reason::INVALID_CHARACTER:
                return "invalid_character";
            case NpcReadiness::Reason::EXCLUDED:
                return "excluded";
            case NpcReadiness::Reason::PREFERENCE_UNKNOWN:
                return "preference_unknown";
        }
        return "unknown";
    }

    bool NpcRegistration::send(const Agent& argAgent, const std::string& argPreviousName) {
        // A 202 only means accepted; the result arrives over the WebSocket and onResult stores it.
        // gamets is when the NPC was met, so a repeated request places it at the same moment.
        // plugin is omitted for FF (run-time) rids, which no plugin owns; the server keys them by rid.
        // playthrough_id is ignored by the server, which holds a single playthrough. session_id is the
        // session read here and request_id is new for this attempt; the server echoes both in
        // npc.add.result.
        nlohmann::json npc = {{"rid", argAgent.rid}, {"base_rid", argAgent.baseRid}, {"name", argAgent.name}, {"gender", argAgent.gender},
            {"playthrough_id", SaveState::playthroughId()}};
        if (!argAgent.plugin.empty()) {
            npc["plugin"] = argAgent.plugin;
        }
        if (!argAgent.templateRid.empty() && !argAgent.templatePlugin.empty()) {
            npc[TEMPLATE_RID_FIELD] = argAgent.templateRid;
            npc[TEMPLATE_PLUGIN_FIELD] = argAgent.templatePlugin;
        }
        if (!argAgent.race.empty()) {
            npc["race"] = argAgent.race;
        }
        if (!argAgent.className.empty()) {
            npc["class"] = argAgent.className;
        }
        if (!argAgent.activation.empty()) {
            npc[ACTIVATION_FIELD] = argAgent.activation;
        }
        if (!argPreviousName.empty()) {
            npc[PREVIOUS_NAME_FIELD] = argPreviousName;
        }
        if (!argAgent.voiceId.empty()) {
            npc[VOICE_FIELD] = argAgent.voiceId;
            npc[VOICE_TYPE_FIELD] = argAgent.voiceTypeRid;
        }

        // An NPC met during a load has no time yet; it is placed at the moment it is first sent.
        const auto gamets = argAgent.gamets > 0 ? argAgent.gamets : SaveState::currentGamets();
        const auto rid = argAgent.rid;
        // Read once, before the state changes: an NPC met while no session is ready stays as it was for
        // sendUnfinished(). The answer callback carries its own session and request_id, and the registry
        // compares both, so an answer that arrives after another load began, after a later attempt or
        // after another actor took this FF rid changes nothing.
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!session) {
            spdlog::info("npc_add_skipped rid={} reason=game_not_ready", rid);
            return false;
        }
        const auto requestId = Uuid::random();
        // Recorded before queuing, as the worker may answer before post() returns. The connection is the
        // one open now, welcomed or not; readiness only trusts a result that arrives on that same one.
        AgentRegistry::get().markSent(rid, session->sessionId, requestId, argPreviousName, ServerSocket::get().connectionEpoch());
        const auto onAnswer = [rid, requestSession = *session, requestId](const ApiResponse& argResponse) {
            // Withdrawn requests never reached the server, so they may be sent again. Any 2xx waits for
            // npc.add.result. A 4xx is the server refusing the request. Anything else (no answer, 5xx)
            // leaves the outcome unknown: the agent stays SENT and is not sent again automatically.
            if (argResponse.withdrawn) {
                AgentRegistry::get().markUnsent(rid, requestSession.sessionId, requestId);
                return;
            }
            if (!LoadEpoch::matches(requestSession) || (argResponse.status >= 200 && argResponse.status < 300)) {
                return;
            }
            if (argResponse.status >= 400 && argResponse.status < 500) {
                const auto error = argResponse.body.is_object() && argResponse.body.contains("error") ? argResponse.body["error"].dump() : "";
                const auto reason = argResponse.status == 400 ? std::string("bad_request") : std::format("http_{}", argResponse.status);
                AgentResult refused;
                refused.reason = reason;
                if (AgentRegistry::get().setResult(rid, requestSession.sessionId, requestId, refused)) {
                    spdlog::warn("npc_add_rejected rid={} status={} error={} request_id={}", rid, argResponse.status, error, requestId);
                }
                return;
            }
            spdlog::warn("npc_add_outcome_unknown rid={} status={} error={} request_id={}", rid, argResponse.status, argResponse.error, requestId);
        };
        nlohmann::json body = {{"type", "npc.add"}, {SESSION_FIELD, session->sessionId}, {REQUEST_FIELD, requestId}, {"gamets", gamets},
            {"npc", std::move(npc)}};
        if (!ApiClient::get().post(ADD_PATH, std::move(body), onAnswer, session->localEpoch)) {
            // Refused by the queue, so nothing was sent: back to UNSENT, keeping the rename for the next attempt.
            AgentRegistry::get().markUnsent(rid, session->sessionId, requestId);
            spdlog::warn("npc_add_not_queued rid={} request_id={}", rid, requestId);
            return false;
        }
        spdlog::info("npc_add_queued rid={} plugin={} name={} session_id={} request_id={}", rid, argAgent.plugin, argAgent.name, session->sessionId, requestId);
        return true;
    }
}
