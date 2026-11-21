// Finds the actors inside the camera's view with a clear line of sight from the player.
#include "skyrim/ActorsInView.h"

#include <algorithm>

namespace chim {
    namespace {
        // Roughly chest height of a standing humanoid, so an actor whose feet are off screen still counts.
        constexpr float CHEST_HEIGHT = 80.0f;
        // Points this close to the screen edge are treated as outside: the actor is mostly cut off.
        constexpr float SCREEN_MARGIN = 0.05f;

        // True when argPoint projects inside the camera's picture, in front of the camera.
        bool isOnScreen(const RE::NiCamera& argCamera, const RE::NiPoint3& argPoint) {
            float x = 0.0f;
            float y = 0.0f;
            float depth = 0.0f;
            if (!RE::NiCamera::WorldPtToScreenPt3(argCamera.GetRuntimeData().worldToCam, argCamera.GetRuntimeData2().port, argPoint, x, y, depth, 1e-5f)) {
                return false;
            }
            return depth > 0.0f && x >= SCREEN_MARGIN && x <= 1.0f - SCREEN_MARGIN && y >= SCREEN_MARGIN && y <= 1.0f - SCREEN_MARGIN;
        }
    }

    std::vector<ActorInView> ActorsInView::read(float argMaxDistance, std::size_t argLimit) {
        std::vector<ActorInView> inView;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* processLists = RE::ProcessLists::GetSingleton();
        const auto camera = RE::Main::WorldRootCamera();
        if (!player || !processLists || !camera || argLimit == 0 || processLists->highActorHandles.size() > MAX_ACTORS_SCANNED) {
            return inView;
        }

        // Cheap checks first: state, distance and the camera's picture. Sight is asked only for the nearest.
        std::vector<std::pair<float, RE::NiPointer<RE::Actor>>> candidates;
        const auto origin = player->GetPosition();
        for (auto& handle : processLists->highActorHandles) {
            auto actor = handle.get();
            if (!actor || actor->IsPlayerRef() || actor->IsDead() || actor->IsDisabled() || !actor->Is3DLoaded()) {
                continue;
            }
            auto chest = actor->GetPosition();
            const auto distance = origin.GetDistance(chest);
            chest.z += CHEST_HEIGHT;
            if (distance <= argMaxDistance && isOnScreen(*camera, chest)) {
                candidates.emplace_back(distance, std::move(actor));
            }
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto& argLeft, const auto& argRight) { return argLeft.first < argRight.first; });

        std::size_t sightChecks = 0;
        for (const auto& [distance, actor] : candidates) {
            if (inView.size() >= argLimit || sightChecks >= MAX_SIGHT_CHECKS) {
                break;
            }
            ++sightChecks;
            bool unused = false;
            if (player->HasLineOfSight(actor.get(), unused)) {
                inView.push_back({actor->GetFormID(), distance});
            }
        }
        return inView;
    }
}
