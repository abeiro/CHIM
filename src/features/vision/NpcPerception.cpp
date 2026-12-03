// Point-of-view scans sent to the server. See NpcPerception.h.
#include "features/vision/NpcPerception.h"

#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "features/connection/ServerHandshake.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "net/ApiClient.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/PerceptionScan.h"

#include <cmath>

namespace chim {
    namespace {
        float currentGameDays() {
            const auto* calendar = RE::Calendar::GetSingleton();
            return calendar ? calendar->GetCurrentGameTime() : 0.0f;
        }
    }

    NpcPerception& NpcPerception::get() {
        static NpcPerception instance;
        return instance;
    }

    std::optional<nlohmann::json> NpcPerception::scan(RE::Actor* argNpc) {
        const auto& config = Config::get();
        if (!config.perceptionEnabled || !argNpc || !ServerHandshake::get().npcPerceptionGeneration()) {
            return std::nullopt;
        }
        const auto* cell = argNpc->GetParentCell();
        const float range = cell && cell->IsInteriorCell() ? config.perceptionInteriorRange : config.perceptionExteriorRange;
        const auto reading = PerceptionScan::read(argNpc, config.perceptionFovDegrees, range);
        if (!reading) {
            return std::nullopt;
        }
        spdlog::debug("npc_perception_scan rid={} tags={} visited={} sight_checks={} partial={}", ReferenceResolver::toRid(argNpc->GetFormID()),
            reading->tags.size(), reading->visited, reading->sightChecks, reading->partial);
        return reading->toJson();
    }

    bool NpcPerception::due(RE::Actor& argNpc, float argGameDays) {
        std::lock_guard lock(mutex);
        const auto found = last.find(argNpc.GetFormID());
        if (found == last.end()) {
            return true;
        }
        const auto* cell = argNpc.GetParentCell();
        const auto moved = found->second.position.GetDistance(argNpc.GetPosition());
        const auto minutes = (argGameDays - found->second.gameDays) * 1440.0f;
        return !cell || cell->GetFormID() != found->second.cellId || !std::isfinite(moved) || moved >= RESCAN_DISTANCE
            || minutes >= RESCAN_GAME_MINUTES || minutes < 0.0f;
    }

    void NpcPerception::remember(RE::Actor& argNpc, float argGameDays) {
        const auto* cell = argNpc.GetParentCell();
        std::lock_guard lock(mutex);
        // A handful of NPCs are talked to in a session; the table is cleared well before it could grow large.
        if (last.size() > 256) {
            last.clear();
        }
        last[argNpc.GetFormID()] = {cell ? cell->GetFormID() : 0u, argNpc.GetPosition(), argGameDays};
    }

    std::optional<nlohmann::json> NpcPerception::forDialogue(RE::Actor* argNpc) {
        if (!argNpc || !ActorCondition::onMainThread()) {
            return std::nullopt;
        }
        const auto days = currentGameDays();
        if (!due(*argNpc, days)) {
            return std::nullopt;
        }
        auto value = scan(argNpc);
        if (value) {
            remember(*argNpc, days);
        }
        return value;
    }

    void NpcPerception::onActivated(RE::Actor* argNpc) {
        if (!argNpc || !ActorCondition::onMainThread()) {
            return;
        }
        const auto readyEpoch = LoadEpoch::ready();
        const auto session = LoadEpoch::sessionOf(readyEpoch);
        if (!session || session->playthroughId.empty()) {
            return;
        }
        auto value = scan(argNpc);
        if (!value) {
            return;
        }
        remember(*argNpc, currentGameDays());
        const auto rid = ReferenceResolver::toRid(argNpc->GetFormID());
        nlohmann::json body = {{"type", "npc.perception"}, {"playthrough_id", session->playthroughId}, {"session_id", session->sessionId},
            {"gamets", SaveState::currentGamets()}, {"npc_perception", std::move(*value)}};
        const auto onAnswer = [rid](const ApiResponse& argResponse) {
            if (argResponse.withdrawn) {
                return;
            }
            std::string outcome;
            if (argResponse.status == 200 && argResponse.body.is_object() && argResponse.body.contains("outcome") && argResponse.body["outcome"].is_string()) {
                outcome = argResponse.body["outcome"].get<std::string>();
            }
            spdlog::info("npc_perception_posted rid={} status={} outcome={}", rid, argResponse.status, outcome);
        };
        if (!ApiClient::get().post("/api/v1/perception", std::move(body), onAnswer, readyEpoch)) {
            spdlog::warn("npc_perception_skipped rid={} reason=not_queued", rid);
        }
    }
}
