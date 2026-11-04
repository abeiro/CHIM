// Dialogue requests. See DialogueRequests.h. Field names follow CHEVO's dialogue.request
// (api/v1/dialogue/request.php, tests/dialogue-request-example.php) as summarised in the project
// notes; optional fields whose allowed values are not known yet are left out.

#include "features/dialogue/DialogueRequests.h"

#include "core/AgentRegistry.h"
#include "core/Config.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "features/context/ContextEvents.h"
#include "features/npcs/NpcRegistration.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "features/speech/SpeakerManager.h"
#include "net/ApiClient.h"
#include "ui/ChatView.h"

#include <cmath>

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

    void DialogueRequests::sendPlayerLine(const std::string& argText) {
        // The request is queued after the npc.add for the listener, so the server knows them both.
        if (!SaveState::isTimelineReady()) {
            tellPlayer("Not connected to a game session yet.");
            return;
        }
        const char* reason = "nearest";
        auto*       listener = chooseListener(reason);
        if (!listener) {
            tellPlayer("Nobody is close enough to hear you.");
            return;
        }
        auto*      player = RE::PlayerCharacter::GetSingleton();
        const auto playerName = Text::from(player->GetDisplayFullName());
        const auto listenerName = Text::from(listener->GetDisplayFullName());
        NpcRegistration::onActorLoaded(listener);
        // Every player line starts a new chain: the NPC replies, and later rechat lines between NPCs
        // (player -> NPC1 -> NPC2 -> NPC1...), share it.
        const auto chainId = Uuid::random();

        nlohmann::json body = {{"type", "dialogue.request"}, {"gamets", SaveState::currentGamets()}, {"gametm", ContextEvents::currentGametm()},
            {"chain_id", chainId}, {"location", location()}, {"actors", actorsAround()},
            {"dialogue", {{"speaker_rid", ReferenceResolver::toRid(player->GetFormID())}, {"speaker_name", playerName}, {"text", argText}, {"input_mode", "standard"}}},
            {"routing",
                {{"target_mode", "direct"}, {"listener_rid", ReferenceResolver::toRid(listener->GetFormID())}, {"listener_name", listenerName},
                    {"audience_radius_units", MAX_LISTENER_DISTANCE}, {"source", ROUTING_SOURCE}, {"reason", reason}}}};
        if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
            if (const auto target = pick->target.get()) {
                const auto* base = target->GetBaseObject();
                body["crosshair_target"] = {{"rid", ReferenceResolver::toRid(target->GetFormID())}, {"name", Text::from(target->GetDisplayFullName())},
                    {"form_type", base ? std::string(RE::FormTypeToString(base->GetFormType())) : std::string()},
                    {"distance", player->GetPosition().GetDistance(target->GetPosition())}};
            }
        }

        ChatView::addLine(playerName, argText, "player");
        const bool queued = ApiClient::get().post(REQUEST_PATH, std::move(body), [listenerName](const ApiResponse& argResponse) {
            // 202 means accepted; the reply comes later over the WebSocket. Anything else is shown in
            // the chat from the game thread.
            if (argResponse.status == 202) {
                spdlog::info("dialogue_request_accepted listener={}", listenerName);
                return;
            }
            const auto error = argResponse.body.is_object() && argResponse.body.contains("error") ? argResponse.body["error"].dump() : argResponse.error;
            spdlog::warn("dialogue_request_failed status={} error={}", argResponse.status, error);
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([listenerName]() {
                    ChatView::setStatus({});
                    tellPlayer(listenerName + " did not get your words (server error).");
                });
            }
        });
        if (queued) {
            spdlog::info("dialogue_request_queued listener={:08X} chain_id={}", listener->GetFormID(), chainId);
            ChatView::setStatus("Waiting for " + listenerName + "...");
        } else {
            tellPlayer("The server queue is full; try again.");
        }
    }

    void DialogueRequests::cancelReplies() {
        // Local playback stops at once; the server cancels the requests still being prepared, so their
        // replies never arrive. Without a request id or chain every pending player request is dropped.
        SpeakerManager::get().stopAll();
        ChatView::setStatus({});
        tellPlayer("Reply cancelled.");
        if (SaveState::playthroughId().empty()) {
            return;
        }
        nlohmann::json body = {{"type", "dialogue.cancel"}, {"playthrough_id", SaveState::playthroughId()}, {"gamets", SaveState::currentGamets()},
            {"gametm", ContextEvents::currentGametm()}, {"reason", "player_cancel"}};
        ApiClient::get().post(CANCEL_PATH, std::move(body), [](const ApiResponse& argResponse) {
            if (argResponse.status == 200) {
                spdlog::info("dialogue_cancelled answer={}", argResponse.body.dump());
            } else {
                spdlog::warn("dialogue_cancel_failed status={} error={} answer={}", argResponse.status, argResponse.error, argResponse.body.dump());
            }
        });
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
        // Location name when the player is in a named place, else the cell's name.
        nlohmann::json result = nlohmann::json::object();
        auto*          player = RE::PlayerCharacter::GetSingleton();
        const auto*    cell = player ? player->GetParentCell() : nullptr;
        const auto*    place = player ? player->GetCurrentLocation() : nullptr;
        auto           name = place ? Text::from(place->GetFullName()) : std::string();
        if (name.empty() && cell) {
            name = Text::from(cell->GetFullName());
        }
        if (!name.empty()) {
            result["name"] = name;
        }
        if (cell) {
            result["cell_rid"] = ReferenceResolver::toRid(cell->GetFormID());
        }
        return result;
    }
}
