// Samples nearby pickupable objects and checks their visibility to the answering NPC.
#include "skyrim/NearbyLooseItems.h"

#include "skyrim/ActorCondition.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <string_view>
#include <tuple>

namespace chim {
    namespace {
        constexpr std::size_t MAX_VISITED = 256;
        constexpr std::size_t MAX_SIGHT_CHECKS = 24;
        constexpr std::size_t MAX_ITEMS = 12;
        constexpr float MAX_DISTANCE = 600.0f;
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
        const auto grabbed = player->GetGrabbedRef();
        const auto deadline = std::chrono::steady_clock::now() + WORK_BUDGET;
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
            // Require both a successful sight query and a positive visibility result.
            bool visible = false;
            ++reading.sightChecks;
            if (!listener->HasLineOfSight(ref, visible) || !visible) {
                continue;
            }
            const char* display = ref->GetDisplayFullName();
            const std::string_view name = display ? display : "";
            if (!name.empty() && name.size() <= MAX_NAME_BYTES) {
                reading.items.push_back({candidate->refId, base->GetFormID(), std::string(name),
                    std::string(RE::FormTypeToString(base->GetFormType())), std::sqrt(candidate->distanceSquared)});
            }
        }

        if (!cell->IsAttached() || listener->GetParentCell() != cell || player->GetParentCell() != cell) {
            return std::nullopt;
        }
        return reading;
    }
}
