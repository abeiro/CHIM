// Dialogue requests. See DialogueRequests.h. Field names follow CHEVO's dialogue.request
// (api/v1/dialogue/request.php, tests/dialogue-request-example.php) as summarised in the project
// notes; optional fields whose allowed values are not known yet are left out.

#include "features/dialogue/DialogueRequests.h"

#include "core/AgentRegistry.h"
#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "features/context/ContextEvents.h"
#include "features/dialogue/DialogueResults.h"
#include "features/npcs/NpcRegistration.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "features/speech/SpeakerManager.h"
#include "net/ApiClient.h"
#include "skyrim/WorldObservation.h"
#include "ui/ChatView.h"

#include <atomic>
#include <cmath>
#include <memory>

namespace chim {
    namespace {
        // Distance from the player to argActor, in game units.
        float distanceToPlayer(RE::Actor* argActor) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            return player ? player->GetPosition().GetDistance(argActor->GetPosition()) : INFINITY;
        }

        // True for a living, loaded NPC the plugin manages (not the player).
        bool canListen(RE::Actor* argActor) {
            return argActor && !argActor->IsPlayerRef() && !argActor->IsDead() && argActor->Is3DLoaded() && NpcRegistration::isAllowedKind(argActor);
        }

        // Shows argText in the chat as a system line, such as why a line was not sent.
        void tellPlayer(const std::string& argText) {
            ChatView::addLine({}, argText, "system");
        }
    }

    bool DialogueRequests::sendPlayerLine(const std::string& argText, const std::optional<ConfirmedLoadOrigin>& argOrigin) {
        // A typed line goes to whoever would answer right now, in the load it was typed for. The chat
        // keeps the player's text unless this returns true.
        if (!argOrigin) {
            tellPlayer(SaveState::originProblem());
            return false;
        }
        const char* reason = "nearest";
        auto*       listener = chooseListener(reason);
        if (!listener) {
            tellPlayer("Nobody is close enough to hear you.");
            return false;
        }
        return sendTo(listener, reason, argText, "standard", *argOrigin);
    }

    std::optional<DialogueTarget> DialogueRequests::prepareTarget(std::string& argProblem) {
        // Same choice and wording as a typed line, kept with the confirmed load it was made in.
        const auto origin = SaveState::confirmedOrigin(LoadEpoch::ready());
        if (!origin) {
            argProblem = SaveState::originProblem();
            return std::nullopt;
        }
        DialogueTarget target;
        auto*          listener = chooseListener(target.reason);
        if (!listener) {
            argProblem = "Nobody is close enough to hear you.";
            return std::nullopt;
        }
        target.listenerId = listener->GetFormID();
        target.listenerName = Text::from(listener->GetDisplayFullName());
        target.origin = *origin;
        return target;
    }

    bool DialogueRequests::sendPlayerLine(const std::string& argText, const DialogueTarget& argTarget) {
        // The load and the NPC must still be the ones chosen when the player started speaking. The
        // stored origin is compared with the confirmed load of its own epoch, never replaced by it.
        if (SaveState::confirmedOrigin(argTarget.origin.localEpoch) != argTarget.origin) {
            // Still the ready load, so the NPC is not the problem: its origin was withdrawn (capability
            // lost or origin_required) and the player is told that instead. True keeps the voice path
            // from also saying the NPC can no longer hear.
            if (LoadEpoch::isReady(argTarget.origin.localEpoch) && argTarget.origin.localEpoch == LoadEpoch::current()) {
                spdlog::info("dialogue_request_dropped reason=origin_unavailable listener={:08X} epoch={}", argTarget.listenerId,
                    argTarget.origin.localEpoch);
                const auto problem = SaveState::originProblem();
                tellPlayer(problem);
                RE::DebugNotification(("CHIM: " + problem + " Nothing was sent.").c_str(), nullptr, false);
                return true;
            }
            spdlog::info("dialogue_request_dropped reason=load_changed listener={:08X} epoch={}", argTarget.listenerId, argTarget.origin.localEpoch);
            return false;
        }
        auto* listener = RE::TESForm::LookupByID<RE::Actor>(argTarget.listenerId);
        if (!canListen(listener) || distanceToPlayer(listener) > MAX_LISTENER_DISTANCE) {
            spdlog::info("dialogue_request_dropped reason=listener_unavailable listener={:08X}", argTarget.listenerId);
            return false;
        }
        // A full queue is already told in the chat by sendTo; false here would wrongly say the NPC can
        // no longer hear the player, so the voice path keeps returning true.
        sendTo(listener, argTarget.reason, argText, "voice", argTarget.origin);
        return true;
    }

    bool DialogueRequests::sendTo(RE::Actor* argListener, const char* argReason, const std::string& argText, const char* argInputMode,
        const ConfirmedLoadOrigin& argOrigin) {
        // The request is queued after the npc.add for the listener, so the server knows them both.
        // argOrigin is the confirmed load the caller checked; it is not read again here. The world
        // fields are sampled now, on the game thread, within that load.
        auto*      player = RE::PlayerCharacter::GetSingleton();
        const auto playerName = Text::from(player->GetDisplayFullName());
        const auto listenerName = Text::from(argListener->GetDisplayFullName());
        NpcRegistration::registerActor(argListener);
        // Every player line starts a new chain: the NPC replies, and later rechat lines between NPCs
        // (player -> NPC1 -> NPC2 -> NPC1...), share it.
        const auto chainId = Uuid::random();

        nlohmann::json body = {{"type", "dialogue.request"}, {"playthrough_id", argOrigin.playthroughId}, {"load_generation", argOrigin.loadGeneration},
            {"client_load_id", argOrigin.clientLoadId}, {"gamets", SaveState::currentGamets()}, {"gametm", ContextEvents::currentGametm()},
            {"chain_id", chainId}, {"location", location()}, {"actors", actorsAround()},
            {"dialogue", {{"speaker_rid", ReferenceResolver::toRid(player->GetFormID())}, {"speaker_name", playerName}, {"text", argText}, {"input_mode", argInputMode}}},
            {"routing",
                {{"target_mode", "direct"}, {"listener_rid", ReferenceResolver::toRid(argListener->GetFormID())}, {"listener_name", listenerName},
                    {"audience_radius_units", MAX_LISTENER_DISTANCE}, {"source", ROUTING_SOURCE}, {"reason", argReason}}}};
        if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
            if (const auto target = pick->target.get()) {
                const auto* base = target->GetBaseObject();
                body["crosshair_target"] = {{"rid", ReferenceResolver::toRid(target->GetFormID())}, {"name", Text::from(target->GetDisplayFullName())},
                    {"form_type", base ? std::string(RE::FormTypeToString(base->GetFormType())) : std::string()},
                    {"distance", player->GetPosition().GetDistance(target->GetPosition())}};
            }
        }

        // The server cancels older undelivered player replies before it answers 202, so acceptance also
        // confirms any push-to-talk cancel queued before this request.
        const auto repliesTicket = DialogueResults::olderRepliesTicket();
        const auto onAnswer = [listenerName, repliesTicket, origin = argOrigin](const ApiResponse& argResponse) {
            // 202 means accepted; the reply comes later over the WebSocket. Only a 202 of the load still
            // being played releases the older-replies ticket; a superseded answer has no effect, and a
            // refusal never resends the line.
            if (argResponse.withdrawn) {
                return;
            }
            if (argResponse.status == 202) {
                if (origin.localEpoch != LoadEpoch::current()) {
                    spdlog::info("dialogue_request_accepted_superseded listener={} epoch={}", listenerName, origin.localEpoch);
                    return;
                }
                DialogueResults::releaseOlderReplies(repliesTicket);
                spdlog::info("dialogue_request_accepted listener={}", listenerName);
                return;
            }
            onRefused(argResponse, listenerName, origin);
        };
        const bool queued = ApiClient::get().post(REQUEST_PATH, std::move(body), onAnswer, argOrigin.localEpoch);
        // The player's line is shown only once it is really on its way, so a refused line never
        // appears as said and a retry never shows it twice.
        if (queued) {
            spdlog::info("dialogue_request_queued listener={:08X} chain_id={}", argListener->GetFormID(), chainId);
            ChatView::addLine(playerName, argText, "player");
            ChatView::setStatus("Waiting for " + listenerName + "...");
        } else {
            tellPlayer("The server queue is full; try again.");
        }
        return queued;
    }

    void DialogueRequests::onRefused(const ApiResponse& argResponse, const std::string& argListenerName, const ConfirmedLoadOrigin& argOrigin) {
        // API worker: reads only the answer and its own copy of the origin. A stale_load or
        // origin_required that cannot reach the game thread withholds its own epoch instead
        // (SaveState::onDialogueRefusalUndelivered) and claims no check ran. AddTask may throw after
        // queuing the task, so the task and that fallback share one claim and only one of them acts.
        // Only an AddTask that returned counts as delivered; an exception may carry an empty message.
        const auto& body = argResponse.body;
        const bool  hasCode = argResponse.status == 409 && body.is_object() && body.contains("error") && body["error"].is_string();
        const auto  code = hasCode ? body["error"].get<std::string>() : std::string();
        const bool  staleLoad = code == "stale_load";
        const bool  originRequired = code == "origin_required";
        const auto  error = body.is_object() && body.contains("error") ? body["error"].dump() : argResponse.error;
        spdlog::warn("dialogue_request_failed status={} error={} epoch={}", argResponse.status, error, argOrigin.localEpoch);
        std::shared_ptr<std::atomic<bool>> claimed;
        bool                               delivered = false;
        std::string                        undelivered = "no_task_interface";
        try {
            claimed = std::make_shared<std::atomic<bool>>(false);
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([argListenerName, argOrigin, staleLoad, originRequired, claimed]() {
                    if (claimed->exchange(true)) {
                        spdlog::info("dialogue_refusal_task_ignored epoch={} reason=settled_undelivered", argOrigin.localEpoch);
                        return;
                    }
                    if (staleLoad) {
                        if (SaveState::onDialogueStaleLoad(argOrigin)) {
                            ChatView::setStatus({});
                            tellPlayer(SaveState::STALE_LOAD_NOTICE);
                        }
                        return;
                    }
                    if (originRequired) {
                        if (SaveState::onDialogueOriginRequired(argOrigin)) {
                            ChatView::setStatus({});
                            tellPlayer(SaveState::ORIGIN_REQUIRED_NOTICE);
                        }
                        return;
                    }
                    if (!LoadEpoch::isReady(argOrigin.localEpoch)) {
                        return;
                    }
                    ChatView::setStatus({});
                    tellPlayer(argListenerName + " did not get your words (server error).");
                });
                delivered = true;
            }
        } catch (const std::exception& argError) {
            undelivered = argError.what();
            if (undelivered.empty()) {
                undelivered = "exception";
            }
        } catch (...) {
            undelivered = "unknown";
        }
        if (delivered) {
            return;
        }
        // Without a claim nothing was queued; with one, a task that already ran keeps its result.
        if (claimed && claimed->exchange(true)) {
            spdlog::info("dialogue_refusal_delivered_despite_error epoch={} error={}", argOrigin.localEpoch, undelivered);
            return;
        }
        spdlog::error("dialogue_refusal_undelivered epoch={} error={}", argOrigin.localEpoch, undelivered);
        if (staleLoad || originRequired) {
            SaveState::onDialogueRefusalUndelivered(argOrigin.localEpoch, staleLoad);
        }
    }

    void DialogueRequests::cancelReplies() {
        // Local playback stops at once; the server cancels the requests still being prepared, so their
        // replies never arrive. Without a request id or chain every pending player request is dropped.
        SpeakerManager::get().stopAll();
        ChatView::setStatus({});
        tellPlayer("Reply cancelled.");
        const auto originEpoch = LoadEpoch::ready();
        if (originEpoch == 0) {
            return;
        }
        postCancel("player_cancel", DialogueResults::olderRepliesTicket(), originEpoch);
    }

    void DialogueRequests::cancelRepliesForMicrophone() {
        // Until the server confirmed this game it has no replies for it, and none can be cancelled.
        ChatView::setStatus({});
        const auto originEpoch = LoadEpoch::ready();
        if (originEpoch == 0) {
            return;
        }
        postCancel("push_to_talk", DialogueResults::holdOlderReplies(), originEpoch);
    }

    void DialogueRequests::postCancel(const char* argReason, std::uint64_t argTicket, std::uint64_t argOriginEpoch) {
        // Queued behind earlier requests and ahead of later fetches, so once it is answered no fetch
        // can return a reply it cancelled. A full queue or failed answer leaves the fence up.
        // argOriginEpoch is the non-zero epoch the caller checked, so a newer load withdraws it.
        nlohmann::json body = {{"type", "dialogue.cancel"}, {"playthrough_id", SaveState::playthroughId()}, {"gamets", SaveState::currentGamets()},
            {"gametm", ContextEvents::currentGametm()}, {"reason", argReason}};
        const auto onAnswer = [argReason, argTicket](const ApiResponse& argResponse) {
            if (argResponse.status == 200) {
                DialogueResults::releaseOlderReplies(argTicket);
                spdlog::info("dialogue_cancelled reason={} answer={}", argReason, argResponse.body.dump());
            } else {
                spdlog::warn("dialogue_cancel_failed reason={} status={} error={} answer={}", argReason, argResponse.status, argResponse.error,
                    argResponse.body.dump());
            }
        };
        const bool queued = ApiClient::get().post(CANCEL_PATH, std::move(body), onAnswer, argOriginEpoch);
        if (!queued) {
            spdlog::warn("dialogue_cancel_failed reason={} status=0 error=not_queued", argReason);
        }
    }

    std::string DialogueRequests::describeTarget() {
        // Shown in the chat header when it opens.
        const char* reason = nullptr;
        auto*       listener = chooseListener(reason);
        return listener ? Text::from(listener->GetDisplayFullName()) : std::string("nobody nearby");
    }

    RE::Actor* DialogueRequests::chooseListener(const char*& argReason) {
        // The NPC the player is looking at answers; without one, the nearest NPC does.
        if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
            const auto target = pick->target.get();
            auto*      actor = target ? target->As<RE::Actor>() : nullptr;
            if (canListen(actor) && distanceToPlayer(actor) <= MAX_LISTENER_DISTANCE) {
                argReason = "crosshair";
                return actor;
            }
        }
        argReason = "nearest";
        return nearestListener();
    }

    RE::Actor* DialogueRequests::nearestListener() {
        // highActorHandles holds the actors fully processed near the player.
        auto*      processLists = RE::ProcessLists::GetSingleton();
        RE::Actor* nearest = nullptr;
        float      nearestDistance = MAX_LISTENER_DISTANCE;
        if (!processLists) {
            return nullptr;
        }
        for (auto& handle : processLists->highActorHandles) {
            const auto actor = handle.get();
            if (!canListen(actor.get())) {
                continue;
            }
            const auto distance = distanceToPlayer(actor.get());
            if (distance <= nearestDistance) {
                nearestDistance = distance;
                nearest = actor.get();
            }
        }
        return nearest;
    }

    nlohmann::json DialogueRequests::actorsAround() {
        // Every managed-kind actor within the listen distance; companions are the player's teammates.
        nlohmann::json present = nlohmann::json::array();
        nlohmann::json companions = nlohmann::json::array();
        auto*          processLists = RE::ProcessLists::GetSingleton();
        const auto     radius = Config::get().listenDistance;
        if (!processLists) {
            return {{"present", std::move(present)}, {"companions", std::move(companions)}};
        }
        for (auto& handle : processLists->highActorHandles) {
            const auto actor = handle.get();
            if (!canListen(actor.get())) {
                continue;
            }
            const auto distance = distanceToPlayer(actor.get());
            if (distance > radius) {
                continue;
            }
            const auto rid = ReferenceResolver::toRid(actor->GetFormID());
            const auto agent = AgentRegistry::get().find(rid);
            present.push_back({{"rid", rid}, {"name", Text::from(actor->GetDisplayFullName())}, {"distance", std::round(distance * 100.0f) / 100.0f},
                {"is_creature", !actor->HasKeywordString("ActorTypeNPC")}, {"managed", agent && agent->state == Agent::State::MANAGED}});
            if (actor->IsPlayerTeammate()) {
                companions.push_back({{"rid", rid}, {"name", Text::from(actor->GetDisplayFullName())}});
            }
        }
        return {{"present", std::move(present)}, {"companions", std::move(companions)}};
    }

    nlohmann::json DialogueRequests::location() {
        // Same reader and same JSON as the location event, so both describe a place the same way.
        // Without a player nothing is known and the object stays empty.
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return nlohmann::json::object();
        }
        return ContextEvents::locationJson(WorldObservation::read(player->GetCurrentLocation(), player->GetParentCell()));
    }
}
