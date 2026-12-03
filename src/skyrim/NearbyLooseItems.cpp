// Samples nearby pickupable objects and checks their visibility to the answering NPC.
#include "skyrim/NearbyLooseItems.h"

#include "skyrim/ActorCondition.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <string_view>
#include <tuple>

namespace chim {
    namespace {
        constexpr std::size_t MAX_VISITED = 256;
        constexpr std::size_t MAX_SIGHT_CHECKS = 24;
        constexpr std::size_t MAX_ITEMS = 12;
        constexpr float MAX_DISTANCE = 600.0f;
        constexpr float MAX_EYE_OFFSET = 256.0f;
        constexpr float MAX_CENTER_OFFSET = 96.0f;
        constexpr float MAX_SIGHT_LENGTH = 800.0f;
        constexpr float SIGHT_EXTENSION = 4.0f;
        // The maintained CHIM camera pick preserves the observer's Havok system group (upper 16 bits).
        constexpr std::uint32_t HAVOK_SYSTEM_GROUP_MASK = 0xFFFF0000u;
        constexpr auto WORK_BUDGET = std::chrono::milliseconds(2);
        constexpr std::size_t MAX_NAME_BYTES = 384;

        struct Candidate {
            RE::NiPointer<RE::TESObjectREFR> ref;
            std::uint32_t refId;
            float distanceSquared;
        };

        // Restricts the sample to ordinary pickupable types with playable base forms.
        bool isLooseType(const RE::TESForm& base) {
            using RE::FormType;
            switch (base.GetFormType()) {
                case FormType::Weapon:
                case FormType::Armor:
                case FormType::Ammo:
                case FormType::Misc:
                case FormType::Book:
                case FormType::AlchemyItem:
                case FormType::Ingredient:
                case FormType::KeyMaster:
                case FormType::SoulGem:
                case FormType::Scroll:
                    return base.GetPlayable();
                default:
                    return false;
            }
        }

        // A successful ray must hit the exact item first. A miss, self-hit or unidentified
        // collision cannot show that a world object is potentially visible.
        bool hitsItemFirst(RE::bhkWorld& world, float scale, std::uint32_t filter, const RE::NiPoint3& eye,
            RE::TESObjectREFR& item) {
            const auto* model = item.Get3D();
            if (!model || !std::isfinite(model->worldBound.radius) || model->worldBound.radius <= 0.0f) {
                return false;
            }
            const auto center = model->worldBound.center;
            const auto offset = center.GetSquaredDistance(item.GetPosition());
            const auto delta = center - eye;
            const auto length = delta.Length();
            if (!std::isfinite(offset) || offset > MAX_CENTER_OFFSET * MAX_CENTER_OFFSET
                || !std::isfinite(length) || length <= 0.0f || length + SIGHT_EXTENSION > MAX_SIGHT_LENGTH) {
                return false;
            }

            RE::bhkPickData pick{};
            pick.rayInput.from = RE::hkVector4(eye * scale);
            pick.rayInput.to = RE::hkVector4((eye + delta * (1.0f + SIGHT_EXTENSION / length)) * scale);
            pick.rayInput.filterInfo = filter;
            if (!world.PickObject(pick) || !pick.rayOutput.HasHit() || !std::isfinite(pick.rayOutput.hitFraction)
                || pick.rayOutput.hitFraction < 0.0f || pick.rayOutput.hitFraction > 1.0f) {
                return false;
            }
            const auto* hit = RE::TESHavokUtilities::FindCollidableRef(*pick.rayOutput.rootCollidable);
            return hit == &item;
        }
    }

    std::optional<NearbyLooseItemsReading> NearbyLooseItems::read(RE::Actor* listener, std::uint32_t expectedRef) {
        // The pinned SDK cannot report the player's grabbed reference on VR.
        if (!ActorCondition::onMainThread() || REL::Module::IsVR() || !listener
            || expectedRef == 0 || listener->GetFormID() != expectedRef
            || listener->IsPlayerRef() || listener->IsDead() || listener->IsDisabled() || listener->IsDeleted()
            || !listener->Is3DLoaded() || !listener->GetActorRuntimeData().currentProcess) {
            return std::nullopt;
        }
        const auto* cell = listener->GetParentCell();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!cell || !cell->IsAttached() || !cell->GetFormID() || !player || player->GetParentCell() != cell) {
            return std::nullopt;
        }
        const auto origin = listener->GetPosition();
        const auto deadline = std::chrono::steady_clock::now() + WORK_BUDGET;
        auto* world = cell->GetbhkWorld();
        const auto* controller = listener->GetCharController();
        if (!world || !controller) {
            return std::nullopt;
        }
        std::uint32_t actorFilter = 0;
        controller->GetCollisionFilterInfo(actorFilter);
        const auto systemGroup = actorFilter & HAVOK_SYSTEM_GROUP_MASK;
        const auto scale = RE::bhkWorld::GetWorldScale();
        if (!systemGroup || !std::isfinite(scale) || scale <= 0.0f) {
            return std::nullopt;
        }
        const auto filter = static_cast<std::uint32_t>(RE::COL_LAYER::kItemPicker) | systemGroup;
        const auto unknown = std::numeric_limits<float>::quiet_NaN();
        RE::NiPoint3 eye{unknown, unknown, unknown}, direction{unknown, unknown, unknown};
        listener->GetEyeVector(eye, direction, false);
        const auto eyeOffset = eye.GetSquaredDistance(origin);
        if (!std::isfinite(eyeOffset) || eyeOffset <= 0.0f || eyeOffset > MAX_EYE_OFFSET * MAX_EYE_OFFSET) {
            return std::nullopt;
        }
        const auto grabbed = player->GetGrabbedRef();
        // Read the crosshair once, on this thread, so every row is marked against the same frame.
        const auto* pick = RE::CrosshairPickData::GetSingleton();
        const auto lookedAt = pick ? pick->target.get() : RE::NiPointer<RE::TESObjectREFR>();
        NearbyLooseItemsReading reading{cell->GetFormID()};
        std::array<Candidate, MAX_VISITED> candidates{};
        std::size_t candidateCount = 0;

        // The SDK locks the cell during the visit. Retain only bounded strong references and
        // leave sight queries and display-name work until after the visitor releases the lock.
        using Visit = RE::BSContainer::ForEachResult;
        cell->ForEachReference([&](RE::TESObjectREFR* ref) {
            ++reading.visited;
            if (ref != grabbed.get() && ref->GetFormID() != 0 && ref->GetParentCell() == cell
                && !ref->IsDisabled() && !ref->IsDeleted()) {
                const auto distanceSquared = origin.GetSquaredDistance(ref->GetPosition());
                if (std::isfinite(distanceSquared)
                    && distanceSquared <= MAX_DISTANCE * MAX_DISTANCE) {
                    candidates[candidateCount++] = {RE::NiPointer<RE::TESObjectREFR>(ref), ref->GetFormID(), distanceSquared};
                }
            }
            if (reading.visited == MAX_VISITED || std::chrono::steady_clock::now() >= deadline) {
                reading.partial = true;
                return Visit::kStop;
            }
            return Visit::kContinue;
        });

        const auto end = candidates.begin() + candidateCount;
        std::sort(candidates.begin(), end, [](const Candidate& left, const Candidate& right) {
            return std::tie(left.distanceSquared, left.refId) < std::tie(right.distanceSquared, right.refId);
        });
        reading.items.reserve(MAX_ITEMS);
        for (auto candidate = candidates.begin(); candidate != end; ++candidate) {
            if (reading.items.size() == MAX_ITEMS || reading.sightChecks == MAX_SIGHT_CHECKS
                || std::chrono::steady_clock::now() >= deadline) {
                reading.partial = true;
                break;
            }
            auto* ref = candidate->ref.get();
            const auto* base = ref->GetBaseObject();
            if (ref->GetParentCell() != cell || ref->IsDisabled() || ref->IsDeleted() || !ref->Is3DLoaded()
                || ref->IsActivationBlocked() || !base || !base->GetFormID() || !isLooseType(*base)) {
                continue;
            }
            // Skyrim's non-player Actor::HasLineOfSight path rejects non-actor targets.
            ++reading.sightChecks;
            if (!hitsItemFirst(*world, scale, filter, eye, *ref)) {
                continue;
            }
            const char* display = ref->GetDisplayFullName();
            const std::string_view name = display ? display : "";
            if (!name.empty() && name.size() <= MAX_NAME_BYTES) {
                // IsCrimeToActivate is the engine's own Steal decision for the player: the reference owner, else
                // the cell owner, with faction ownership allowed only while the player is in that faction at the
                // required rank. It only reads ownership data, so it is safe on the main thread here.
                reading.items.push_back({candidate->refId, base->GetFormID(), std::string(name),
                    std::string(RE::FormTypeToString(base->GetFormType())), std::sqrt(candidate->distanceSquared),
                    ref->IsCrimeToActivate(), lookedAt.get() == ref});
            }
        }

        if (!cell->IsAttached() || listener->GetParentCell() != cell || player->GetParentCell() != cell) {
            return std::nullopt;
        }
        return reading;
    }
}
