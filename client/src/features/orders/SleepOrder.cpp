// Closest free bed near the player, and the exact occupied-bed proof. See SleepOrder.h. The visit is
// the same bounded loaded-reference scan the seat search uses. Occupancy is the actor's occupied
// furniture plus the bed's reserved markers.

#include "features/orders/SleepOrder.h"

#include "skyrim/ActorCondition.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <unordered_set>
#include <vector>

namespace chim {
    namespace {
        // How far from the player a bed is still near, and how far above or below it may be. These match
        // the seat search defaults so another floor and a distant exterior cell stay out.
        constexpr float SEARCH_RADIUS = 1500.0f;
        constexpr float MAX_HEIGHT_DIFFERENCE = 256.0f;
        // References looked at by one search; a busy exterior stays bounded.
        constexpr std::size_t MAX_VISITED = 4096;
        // Furniture kept for the detailed checks after the visit.
        constexpr std::size_t MAX_FURNITURE = 256;
        constexpr auto MAX_SEARCH_TIME = std::chrono::milliseconds(4);
        // Side of an exterior grid cell in game units.
        constexpr float EXTERIOR_CELL_SIZE = 4096.0f;
        // Largest radius the cell lookup honours; at most 5 x 5 exterior cells are looked up.
        constexpr float MAX_CELL_SEARCH_RADIUS = 8192.0f;
        // furnFlags holds one "marker enabled" bit for each of the first 24 markers.
        constexpr std::uint32_t FLAGGED_MARKERS = 24;

        // True when argBed's loaded model has an enabled marker that can sleep. A missing model or marker
        // node has no sleep position to offer.
        bool hasSleepMarker(const RE::TESObjectREFR& argBed) {
            const auto* furniture = argBed.GetBaseObject() ? argBed.GetBaseObject()->As<RE::TESFurniture>() : nullptr;
            const auto* root = argBed.Get3D();
            const auto* node = root ? netimmerse_cast<RE::BSFurnitureMarkerNode*>(root->GetExtraData("FRN")) : nullptr;
            if (!furniture || !node) {
                return false;
            }
            const auto flags = static_cast<std::uint32_t>(furniture->furnFlags.underlying());
            for (std::uint32_t index = 0; index < node->markers.size(); ++index) {
                const bool enabled = index >= FLAGGED_MARKERS || (flags & (1u << index)) != 0;
                if (enabled && node->markers[index].animationType.all(RE::BSFurnitureMarker::AnimationType::kSleep)) {
                    return true;
                }
            }
            return false;
        }

        // Form ids of furniture occupied by anyone other than argNpc, including the player.
        std::unordered_set<RE::FormID> occupiedFurniture(RE::Actor& argNpc) {
            std::unordered_set<RE::FormID> found;
            const auto record = [&](RE::Actor* argActor) {
                if (!argActor || argActor == &argNpc) {
                    return;
                }
                const auto furniture = argActor->GetOccupiedFurniture().get();
                const auto* reference = furniture.get();
                if (reference && reference->GetFormID() != 0) {
                    found.insert(reference->GetFormID());
                }
            };
            if (auto* lists = RE::ProcessLists::GetSingleton()) {
                lists->ForEachHighActor([&](RE::Actor* argActor) {
                    record(argActor);
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            }
            record(RE::PlayerCharacter::GetSingleton());
            return found;
        }

        // True when another actor occupies argBed or has reserved one of its markers. The order binds the
        // whole furniture reference, so one other occupant or reservation keeps the bed.
        bool inUse(RE::TESObjectREFR& argBed, RE::Actor& argNpc, const std::unordered_set<RE::FormID>& argOccupied) {
            if (argOccupied.find(argBed.GetFormID()) != argOccupied.end()) {
                return true;
            }
            const auto* reserved = argBed.extraList.GetByType<RE::ExtraReservedMarkers>();
            if (!reserved) {
                return false;
            }
            const auto npcHandle = argNpc.GetHandle();
            for (const auto& entry : reserved->reservedMarkerArray) {
                if (entry.actorinMarker != npcHandle) {
                    return true;
                }
            }
            return false;
        }

        // The cells a search visits: the player's interior cell, or the attached exterior cells that the
        // square of side 2 * argRadius around the player touches. TES::ForEachReferenceInRange is not
        // used: it also reads TES::worldSpace, which held a bad pointer in an interior on 1.6.1170 and
        // crashed in GetSkyCell. TES::GetCell is the engine's own lookup of the loaded cell at a point.
        std::vector<RE::TESObjectCELL*> cellsInRange(RE::TES& argTes, RE::PlayerCharacter& argPlayer, float argRadius) {
            std::vector<RE::TESObjectCELL*> cells;
            auto* parent = argPlayer.GetParentCell();
            if (!parent) {
                return cells;
            }
            if (parent->IsInteriorCell()) {
                cells.push_back(parent);
                return cells;
            }
            // Every exterior grid cell the square overlaps is looked up once, at its centre, so the lookup
            // never lands on a cell boundary and no cell between the square's edges is skipped.
            const auto origin = argPlayer.GetPosition();
            const float radius = std::isfinite(argRadius) ? std::clamp(argRadius, 0.0f, MAX_CELL_SEARCH_RADIUS) : 0.0f;
            if (std::isfinite(origin.x) && std::isfinite(origin.y)) {
                const auto firstX = static_cast<std::int32_t>(std::floor((origin.x - radius) / EXTERIOR_CELL_SIZE));
                const auto lastX = static_cast<std::int32_t>(std::floor((origin.x + radius) / EXTERIOR_CELL_SIZE));
                const auto firstY = static_cast<std::int32_t>(std::floor((origin.y - radius) / EXTERIOR_CELL_SIZE));
                const auto lastY = static_cast<std::int32_t>(std::floor((origin.y + radius) / EXTERIOR_CELL_SIZE));
                for (auto cellX = firstX; cellX <= lastX; ++cellX) {
                    for (auto cellY = firstY; cellY <= lastY; ++cellY) {
                        const RE::NiPoint3 centre{(static_cast<float>(cellX) + 0.5f) * EXTERIOR_CELL_SIZE, (static_cast<float>(cellY) + 0.5f) * EXTERIOR_CELL_SIZE, origin.z};
                        auto* cell = argTes.GetCell(centre);
                        if (cell && cell->IsAttached() && !cell->IsInteriorCell() && std::find(cells.begin(), cells.end(), cell) == cells.end()) {
                            cells.push_back(cell);
                        }
                    }
                }
            }
            if (std::find(cells.begin(), cells.end(), parent) == cells.end()) {
                cells.push_back(parent);
            }
            return cells;
        }

        // True when argReference is in any quest alias. That furniture belongs to a quest or another order.
        bool inAnyAlias(RE::TESObjectREFR& argReference) {
            auto* extra = argReference.extraList.GetByType<RE::ExtraAliasInstanceArray>();
            if (!extra) {
                return false;
            }
            const RE::BSReadLockGuard lock(extra->lock);
            return !extra->aliases.empty();
        }

        // The handle argBed has now, when that handle still names argBed and the same form id.
        std::optional<SelectedBed> boundBed(RE::TESObjectREFR& argBed) {
            if (argBed.GetFormID() == 0 || RE::TESForm::LookupByID<RE::TESObjectREFR>(argBed.GetFormID()) != &argBed) {
                return std::nullopt;
            }
            const auto handle = argBed.GetHandle();
            const auto held = handle.get();
            if (!held || held.get() != &argBed || held->GetFormID() != argBed.GetFormID()) {
                return std::nullopt;
            }
            return SelectedBed{handle, argBed.GetFormID()};
        }
    }

    BedSelection SleepOrder::select(RE::PlayerCharacter& argPlayer, RE::Actor& argNpc, std::span<const RE::FormID> argSkip) {
        // Off the game thread nothing is read. A player with no cell has nowhere to search.
        BedSelection selection;
        auto* tes = RE::TES::GetSingleton();
        if (!ActorCondition::onMainThread() || !tes || !argPlayer.GetParentCell()) {
            return selection;
        }
        // First a cheap visit of the loaded references in range, holding only strong references to
        // furniture. The model, alias and occupancy checks run after the visit releases its locks.
        const auto deadline = std::chrono::steady_clock::now() + MAX_SEARCH_TIME;
        std::vector<RE::NiPointer<RE::TESObjectREFR>> furniture;
        furniture.reserve(MAX_FURNITURE);
        std::size_t visited = 0;
        const auto origin = argPlayer.GetPosition();
        for (auto* cell : cellsInRange(*tes, argPlayer, SEARCH_RADIUS)) {
            if (selection.partial) {
                break;
            }
            cell->ForEachReferenceInRange(origin, SEARCH_RADIUS, [&](RE::TESObjectREFR* argReference) {
                ++visited;
                const auto* base = argReference ? argReference->GetBaseObject() : nullptr;
                if (base && base->Is(RE::FormType::Furniture) && !argReference->IsDisabled() && !argReference->IsDeleted()) {
                    furniture.emplace_back(argReference);
                }
                if (visited >= MAX_VISITED || furniture.size() >= MAX_FURNITURE || std::chrono::steady_clock::now() >= deadline) {
                    selection.partial = true;
                    return RE::BSContainer::ForEachResult::kStop;
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }

        const auto occupied = occupiedFurniture(argNpc);
        const auto playerPosition = argPlayer.GetPosition();
        struct RankedBed {
            SelectedBed bed;
            float rank = 0.0f;
        };
        std::vector<RankedBed> beds;
        for (const auto& reference : furniture) {
            auto& bed = *reference;
            const auto* base = bed.GetBaseObject() ? bed.GetBaseObject()->As<RE::TESFurniture>() : nullptr;
            if (!base || base->IsDeleted() || !bed.Is3DLoaded() || bed.IsDisabled() || bed.IsDeleted() ||
                bed.GetWorldspace() != argPlayer.GetWorldspace() ||
                (!argPlayer.GetWorldspace() && bed.GetParentCell() != argPlayer.GetParentCell())) {
                continue;
            }
            // Sleep-capable is the furniture flag. The loaded model must also show an enabled sleep marker.
            if (!base->furnFlags.any(RE::TESFurniture::ActiveMarker::kCanSleep) || !hasSleepMarker(bed)) {
                continue;
            }
            const auto height = std::fabs(bed.GetPositionZ() - playerPosition.z);
            const auto distance = playerPosition.GetDistance(bed.GetPosition());
            if (!std::isfinite(height) || !std::isfinite(distance) || height > MAX_HEIGHT_DIFFERENCE || distance > SEARCH_RADIUS) {
                continue;
            }
            if (std::find(argSkip.begin(), argSkip.end(), bed.GetFormID()) != argSkip.end() || inAnyAlias(bed) || inUse(bed, argNpc, occupied)) {
                continue;
            }
            const auto bound = boundBed(bed);
            if (!bound) {
                continue;
            }
            beds.push_back({*bound, distance + height});
        }

        // Nearest to the player first. A step up or down counts as extra distance, and ties go by form id.
        std::sort(beds.begin(), beds.end(), [](const RankedBed& argLeft, const RankedBed& argRight) {
            return argLeft.rank != argRight.rank ? argLeft.rank < argRight.rank : argLeft.bed.formId < argRight.bed.formId;
        });
        if (!beds.empty()) {
            selection.bed = beds.front().bed;
        }
        return selection;
    }

    std::optional<SelectedBed> SleepOrder::occupiedBed(RE::Actor& argNpc) {
        if (!ActorCondition::onMainThread() || argNpc.IsDeleted() || argNpc.IsDisabled() || argNpc.IsDead() || argNpc.GetFormID() == 0 ||
            RE::TESForm::LookupByID<RE::Actor>(argNpc.GetFormID()) != &argNpc) {
            return std::nullopt;
        }
        const auto* state = argNpc.AsActorState();
        if (!state || state->GetSitSleepState() != RE::SIT_SLEEP_STATE::kIsSleeping) {
            return std::nullopt;
        }
        const auto occupied = argNpc.GetOccupiedFurniture();
        const auto bed = occupied.get();
        if (!bed || bed->IsDeleted() || bed->IsDisabled()) {
            return std::nullopt;
        }
        const auto* base = bed->GetBaseObject();
        const auto* furniture = base ? base->As<RE::TESFurniture>() : nullptr;
        if (!furniture || furniture->IsDeleted() || !furniture->furnFlags.any(RE::TESFurniture::ActiveMarker::kCanSleep)) {
            return std::nullopt;
        }
        const auto bound = boundBed(*bed);
        return bound && bound->handle == occupied ? bound : std::nullopt;
    }

    bool SleepOrder::asleepInSelected(RE::Actor& argNpc, const SelectedBed& argBed) {
        const auto occupied = occupiedBed(argNpc);
        return occupied && occupied->handle == argBed.handle && occupied->formId == argBed.formId;
    }
}
