// Automatic NPC headshots. See AutoPortraits.h.

#include "features/vision/AutoPortraits.h"

#include "core/AgentRegistry.h"
#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "features/npcs/ObjectNpcs.h"
#include "features/npcs/NpcRegistration.h"
#include "features/vision/ManualCapture.h"
#include "features/vision/Soulgaze.h"

#include <algorithm>
#include <vector>

namespace chim {
    AutoPortraits& AutoPortraits::get() {
        static auto* instance = new AutoPortraits();
        return *instance;
    }

    bool AutoPortraits::available() {
        // VR renders only an actor under the crosshair, so a headshot of an NPC nobody aims at would always fail.
        return Config::get().visionAutoPortraits && !REL::Module::IsVR() && ManualCapture::hasActorRenderer();
    }

    void AutoPortraits::onManaged(const std::string& argRid, const std::string& argSessionId, const std::string& argImageId) {
        // A result of a new session starts both lists afresh; the server answers again for every NPC after a load.
        std::lock_guard lock(mutex);
        if (argSessionId != sessionId) {
            sessionId = argSessionId;
            images.clear();
            waiting.clear();
            refreshes.clear();
        }
        if (!argImageId.empty()) {
            images[argRid] = argImageId;
            waiting.erase(argRid);
        } else if (!images.contains(argRid) && waiting.size() < MAX_WAITING) {
            waiting.try_emplace(argRid, 0);
        }
    }

    void AutoPortraits::requestRefresh(const std::string& argRid) {
        // Taken before any first headshot; a second request for the same NPC is not queued twice.
        std::lock_guard lock(mutex);
        if (std::none_of(refreshes.begin(), refreshes.end(), [&argRid](const auto& argQueued) { return argQueued.first == argRid; })) {
            refreshes.emplace_back(argRid, std::chrono::steady_clock::now() + REFRESH_TIMEOUT);
        }
    }

    std::string AutoPortraits::imageFor(const std::string& argRid) {
        // Only this session's answers are kept, so an id from another game is never returned.
        std::lock_guard lock(mutex);
        const auto found = images.find(argRid);
        return found != images.end() ? found->second : std::string{};
    }

    void AutoPortraits::onPlayerUpdate() {
        // Cheap until there is work: a clock check, then the lists. Combat, menus, a pause or another capture wait.
        const auto now = std::chrono::steady_clock::now();
        if (running || now < nextCheck) {
            return;
        }
        nextCheck = now + CHECK_INTERVAL;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* ui = RE::UI::GetSingleton();
        if (!available() || !player || player->IsInCombat() || (ui && ui->GameIsPaused()) || Soulgaze::inputBlocked() ||
            ManualCapture::get().isBusy()) {
            return;
        }
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        std::string refresh;
        std::vector<std::string> candidates;
        {
            std::lock_guard lock(mutex);
            if (!session || session->sessionId != sessionId) {
                return;
            }
            while (!refreshes.empty() && refreshes.front().second < now) {
                refreshes.pop_front();
                RE::SendHUDMessage::ShowHUDMessage("CHIM: the new portrait was not taken. Stay near the NPC and try again.", nullptr, false);
            }
            if (!refreshes.empty()) {
                refresh = refreshes.front().first;
            }
            for (const auto& [rid, attempts] : waiting) {
                if (attempts < MAX_ATTEMPTS) {
                    candidates.push_back(rid);
                }
            }
        }
        if (!refresh.empty()) {
            // The NPC the player asked about is taken first; it stays queued until its headshot could start.
            if (start(refresh, true)) {
                std::lock_guard lock(mutex);
                refreshes.pop_front();
            }
            return;
        }
        // Let the renderer collect standing loops from the portraits we already owe before it draws
        // seated or busy actors. Manual refresh stays first. No extra shots and no live pose changes.
        constexpr std::size_t PRIME_LIMIT = 16;
        const auto end = candidates.begin() + std::min(PRIME_LIMIT, candidates.size());
        const auto standing = std::find_if(candidates.begin(), end, [player](const std::string& argRid) {
            const auto agent = AgentRegistry::get().find(argRid);
            if (!agent || agent->state != Agent::State::MANAGED || !agent->actorHandle) {
                return false;
            }
            const auto actor = RE::Actor::LookupByHandle(agent->actorHandle);
            if (!actor || !actor->Is3DLoaded() || actor->IsDisabled() || actor->IsDead() || actor->IsDeleted()) {
                return false;
            }
            const auto* state = actor->AsActorState();
            return state && actor->GetPosition().GetDistance(player->GetPosition()) <= MAX_DISTANCE &&
                state->GetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal && !state->IsWeaponDrawn() &&
                !actor->IsMoving() && !actor->IsInCombat() && !actor->IsSneaking() && !actor->GetOccupiedFurniture().get();
        });
        if (standing != end) {
            std::iter_swap(candidates.begin(), standing);
        }
        for (const auto& rid : candidates) {
            if (start(rid, false)) {
                return;
            }
        }
    }

    bool AutoPortraits::start(const std::string& argRid, bool argRefresh) {
        // The registry's live handle names the actor of this load; an unloaded, far, dead or disabled one waits.
        const auto agent = AgentRegistry::get().find(argRid);
        if (!agent || agent->state != Agent::State::MANAGED) {
            return false;
        }
        RE::NiPointer<RE::TESObjectREFR> subject;
        if (agent->kind == NpcRegistration::OBJECT_KIND) {
            for (const auto& object : ObjectNpcs::around(MAX_DISTANCE)) {
                if (object.rid == argRid) {
                    subject.reset(RE::TESForm::LookupByID<RE::TESObjectREFR>(object.reference));
                    break;
                }
            }
        } else if (agent->actorHandle) {
            const auto actor = RE::Actor::LookupByHandle(agent->actorHandle);
            const auto* player = RE::PlayerCharacter::GetSingleton();
            if (actor && player && actor->Is3DLoaded() && !actor->IsDisabled() && !actor->IsDead() && !actor->IsDeleted() &&
                actor->GetPosition().GetDistance(player->GetPosition()) <= MAX_DISTANCE) {
                subject = actor;
            }
        }
        if (!subject) {
            return false;
        }
        const auto name = Text::limit(agent->name, 64);
        const auto started = ManualCapture::get().startHeadshot(*subject, argRefresh, [this, argRid, argRefresh, name](const std::string& argImageId, bool argStored) {
            running = false;
            nextCheck = std::chrono::steady_clock::now() + PAUSE_AFTER;
            {
                std::lock_guard lock(mutex);
                if (!argImageId.empty()) {
                    images[argRid] = argImageId;
                    waiting.erase(argRid);
                } else if (const auto found = waiting.find(argRid); found != waiting.end()) {
                    ++found->second;
                }
            }
            // Only a refresh the player asked for is announced; automatic headshots are silent.
            if (argRefresh) {
                const auto notice = argStored ? "CHIM: new portrait of " + name + " stored." : "CHIM: the portrait of " + name + " could not be updated.";
                RE::SendHUDMessage::ShowHUDMessage(notice.c_str(), nullptr, false);
            }
        });
        running = started;
        return started;
    }
}
