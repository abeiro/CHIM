// Object binding and eligibility for private narrator entries. See NarratorObject.h.

#include "features/narrator/NarratorObject.h"
#include "skyrim/PluginForms.h"
#include "skyrim/Crosshair.h"

#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorCondition.h"

#include <chrono>

namespace chim {
    namespace {
        // The item last aimed at and when; game thread only. Trusted only while the handle still resolves to that FormID.
        RE::ObjectRefHandle                   recentAimed;
        RE::FormID                            recentAimedId = 0;
        std::chrono::steady_clock::time_point recentAimedAt;
        constexpr auto                        RECENT_AIM_LIFETIME = std::chrono::seconds(5);

        using Json = nlohmann::json;

        // Bounds for one walk of the player's inventory. A larger inventory refuses the object rather
        // than guessing, so the walk can never stall the game thread.
        constexpr std::size_t MAX_INVENTORY_ENTRIES = 4096;
        constexpr std::size_t MAX_EXTRA_LISTS = 4096;
        constexpr std::size_t MAX_PLUGIN_NAME = 260;

        // The FormID with its load-order digits zeroed, as ReferenceResolver::findActor expects. A light
        // plugin (FE prefix) keeps only its 12-bit local part.
        RE::FormID localId(RE::FormID argFormId) {
            return (argFormId >> 24) == 0xFE ? (argFormId & 0xFFF) : (argFormId & 0xFFFFFF);
        }

        // Reads one eight-digit ID field of a binding; anything else is malformed.
        std::optional<RE::FormID> readId(const Json& argBinding, const char* argKey) {
            const auto found = argBinding.find(argKey);
            if (found == argBinding.end() || !found->is_string() || found->get_ref<const std::string&>().size() != 8) {
                return std::nullopt;
            }
            return ReferenceResolver::parseRid(found->get_ref<const std::string&>());
        }

        // Finds the one reference a binding names and its base. A plugin reference is looked up by its
        // plugin and local ID, a runtime reference by its exact FF ID in the current load. The reference
        // must have exactly the bound base; nothing else with the same base or name is ever adopted.
        RE::TESObjectREFR* resolve(const Json& argBinding, RE::TESBoundObject*& argBase) {
            argBase = nullptr;
            auto* data = RE::TESDataHandler::GetSingleton();
            if (!data || !argBinding.is_object() || argBinding.size() != 4) {
                return nullptr;
            }
            const auto refId = readId(argBinding, "ref_id");
            const auto baseId = readId(argBinding, "base_id");
            const auto refPlugin = argBinding.find("ref_plugin");
            const auto basePlugin = argBinding.find("base_plugin");
            if (!refId || !baseId || (*baseId >> 24) != 0 || refPlugin == argBinding.end() || basePlugin == argBinding.end() ||
                !basePlugin->is_string() || (!refPlugin->is_null() && !refPlugin->is_string())) {
                return nullptr;
            }
            RE::TESForm* form = nullptr;
            if (refPlugin->is_null()) {
                form = ReferenceResolver::isRuntimeForm(*refId) ? RE::TESForm::LookupByID(*refId) : nullptr;
            } else if ((*refId >> 24) == 0) {
                form = PluginForms::lookup(*data, *refId, refPlugin->get_ref<const std::string&>());
            }
            auto* reference = form ? form->As<RE::TESObjectREFR>() : nullptr;
            auto* baseForm = PluginForms::lookup(*data, *baseId, basePlugin->get_ref<const std::string&>());
            auto* base = baseForm ? baseForm->As<RE::TESBoundObject>() : nullptr;
            // A runtime reference that is not persistent may be discarded and its ID reused by the engine.
            if (!reference || !base || reference->GetBaseObject() != base || reference->As<RE::Actor>() ||
                (refPlugin->is_null() && !reference->IsPersistent())) {
                return nullptr;
            }
            argBase = base;
            return reference;
        }

        // True when exactly one inventory instance of the base names this reference through its original
        // reference handle, and that instance is a single item. The held original is flagged deleted by the
        // engine while it is in the inventory; that is normal membership, so the flag is not checked here.
        bool held(RE::TESObjectREFR* argReference, RE::TESBoundObject* argBase) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* changes = player ? player->GetInventoryChanges(true) : nullptr;
            if (!changes || !changes->entryList) {
                return false;
            }
            std::size_t entries = 0;
            std::size_t lists = 0;
            std::size_t matches = 0;
            bool single = false;
            for (auto* entry : *changes->entryList) {
                if (++entries > MAX_INVENTORY_ENTRIES) {
                    return false;
                }
                if (!entry || entry->GetObject() != argBase || !entry->extraLists) {
                    continue;
                }
                for (auto* extra : *entry->extraLists) {
                    if (++lists > MAX_EXTRA_LISTS) {
                        return false;
                    }
                    auto* handle = extra ? extra->GetByType<RE::ExtraReferenceHandle>() : nullptr;
                    if (handle && handle->containerRef.get().get() == argReference) {
                        ++matches;
                        single = extra->GetCount() == 1;
                    }
                }
            }
            return matches == 1 && single;
        }
    }

    Json NarratorObject::capture(std::string& argReason, NarratorObjectSelection* argSelection, bool argRecent) {
        // Only a single, enabled, non-actor reference with a lasting identity can be bound.
        if (!ActorCondition::onMainThread()) {
            argReason = "The object cannot be read right now.";
            return nullptr;
        }
        auto* pick = RE::CrosshairPickData::GetSingleton();
        auto aimed = Crosshair::target(pick);
        if (!aimed && argRecent && recentAimedId != 0 && std::chrono::steady_clock::now() - recentAimedAt < RECENT_AIM_LIFETIME) {
            if (auto remembered = recentAimed.get(); remembered && remembered->GetFormID() == recentAimedId) {
                aimed = remembered;
            }
        }
        auto* reference = aimed.get();
        const auto* base = reference ? reference->GetBaseObject() : nullptr;
        if (!reference || !base || reference->As<RE::Actor>() || reference->IsDisabled() || reference->IsDeleted()) {
            argReason = "Look at an item first. Stand close enough to see its name under the crosshair.";
            return nullptr;
        }
        if (reference->extraList.GetCount() != 1) {
            argReason = "A stack cannot be bound. Look at a single object.";
            return nullptr;
        }
        const auto refId = reference->GetFormID();
        const auto baseId = base->GetFormID();
        const bool runtime = ReferenceResolver::isRuntimeForm(refId);
        const auto refPlugin = runtime ? std::string() : ReferenceResolver::owningPlugin(refId);
        const auto basePlugin = ReferenceResolver::owningPlugin(baseId);
        if ((runtime && !reference->IsPersistent()) || (!runtime && refPlugin.empty()) || basePlugin.empty() ||
            refPlugin.size() > MAX_PLUGIN_NAME || basePlugin.size() > MAX_PLUGIN_NAME) {
            argReason = "This object has no lasting identity to bind.";
            return nullptr;
        }
        Json binding{{"ref_plugin", runtime ? Json(nullptr) : Json(refPlugin)},
            {"ref_id", ReferenceResolver::toRid(runtime ? refId : localId(refId))},
            {"base_plugin", basePlugin}, {"base_id", ReferenceResolver::toRid(localId(baseId))}};
        // The written binding must find this exact reference again, or it is never stored.
        RE::TESBoundObject* found = nullptr;
        if (resolve(binding, found) != reference) {
            argReason = "This object has no lasting identity to bind.";
            return nullptr;
        }
        if (argSelection) {
            const auto* cell = reference->GetParentCell();
            const auto* player = RE::PlayerCharacter::GetSingleton();
            const auto* playerCell = player ? player->GetParentCell() : nullptr;
            if (!reference->Is3DLoaded() || !cell || !cell->IsAttached() || !playerCell || !playerCell->IsAttached()) {
                argReason = "The object is no longer available.";
                return nullptr;
            }
            const auto position = reference->GetPosition();
            const auto playerPosition = player->GetPosition();
            const auto playerAngle = player->GetAngle();
            *argSelection = {binding, refId, baseId, cell->GetFormID(), {position.x, position.y, position.z},
                playerCell->GetFormID(), {playerPosition.x, playerPosition.y, playerPosition.z},
                {playerAngle.x, playerAngle.y, playerAngle.z}};
        }
        return binding;
    }

    void NarratorObject::noteAimed(RE::TESObjectREFR* argReference) {
        // Nothing under the crosshair keeps the last item, so it is still there when a power or menu clears the pick.
        if (!argReference || argReference->As<RE::Actor>()) {
            return;
        }
        recentAimed = argReference->GetHandle();
        recentAimedId = argReference->GetFormID();
        recentAimedAt = std::chrono::steady_clock::now();
    }

    bool NarratorObject::revalidate(const NarratorObjectSelection& argSelection) {
        // Focus may remove the live crosshair pick. Its absence never authorizes a new object:
        // the original reference, base, cell and position must still match while the game is paused.
        if (!ActorCondition::onMainThread()) {
            return false;
        }
        auto* ui = RE::UI::GetSingleton();
        if (!ui || !ui->GameIsPaused()) {
            return false;
        }
        RE::TESBoundObject* base = nullptr;
        auto* reference = resolve(argSelection.binding, base);
        const auto* cell = reference ? reference->GetParentCell() : nullptr;
        if (!reference || reference->GetFormID() != argSelection.reference || base->GetFormID() != argSelection.base ||
            reference->IsDisabled() || reference->IsDeleted() || !reference->Is3DLoaded() ||
            reference->extraList.GetCount() != 1 || !cell || !cell->IsAttached() || cell->GetFormID() != argSelection.cell) {
            return false;
        }
        const auto position = reference->GetPosition();
        if (std::array<float, 3>{position.x, position.y, position.z} != argSelection.position) {
            return false;
        }
        const auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* playerCell = player ? player->GetParentCell() : nullptr;
        if (!playerCell || !playerCell->IsAttached() || playerCell->GetFormID() != argSelection.playerCell) {
            return false;
        }
        const auto playerPosition = player->GetPosition();
        const auto playerAngle = player->GetAngle();
        if (std::array<float, 3>{playerPosition.x, playerPosition.y, playerPosition.z} != argSelection.playerPosition ||
            std::array<float, 3>{playerAngle.x, playerAngle.y, playerAngle.z} != argSelection.playerAngle) {
            return false;
        }
        auto* pick = RE::CrosshairPickData::GetSingleton();
        const auto aimed = Crosshair::target(pick);
        return !aimed || aimed.get() == reference;
    }

    std::optional<NarratorObject::Located> NarratorObject::locate(const Json& argBinding, const NarratorObjectSelection* argSelection) {
        // Only the exact reference counts. An unresolved, changed or out-of-reach object refuses the turn.
        if (!ActorCondition::onMainThread()) {
            return std::nullopt;
        }
        RE::TESBoundObject* base = nullptr;
        auto* reference = resolve(argBinding, base);
        if (!reference) {
            return std::nullopt;
        }
        auto* pick = RE::CrosshairPickData::GetSingleton();
        const auto aimed = Crosshair::target(pick);
        const auto* cell = reference->GetParentCell();
        const bool inView = aimed.get() == reference && !reference->IsDisabled() && !reference->IsDeleted() &&
                            reference->Is3DLoaded() && cell && cell->IsAttached() && reference->extraList.GetCount() == 1;
        if (!inView && !held(reference, base) &&
            !(argSelection && argSelection->binding == argBinding && revalidate(*argSelection))) {
            return std::nullopt;
        }
        return Located{reference->GetFormID(), base->GetFormID()};
    }

    std::optional<NarratorObject::Located> NarratorObject::find(const Json& argBinding, bool& argHeld) {
        // The same exact-reference rules as locate(), without the crosshair: a held object counts only as the one
        // count-1 entry naming it, and a world object only while it is loaded, enabled and a single item.
        argHeld = false;
        if (!ActorCondition::onMainThread()) {
            return std::nullopt;
        }
        RE::TESBoundObject* base = nullptr;
        auto* reference = resolve(argBinding, base);
        if (!reference) {
            return std::nullopt;
        }
        const auto* cell = reference->GetParentCell();
        const bool placed = !reference->IsDisabled() && !reference->IsDeleted() && reference->Is3DLoaded() && cell && cell->IsAttached() &&
                            reference->extraList.GetCount() == 1;
        if (!placed) {
            argHeld = held(reference, base);
            if (!argHeld) {
                return std::nullopt;
            }
        }
        return Located{reference->GetFormID(), base->GetFormID()};
    }
}
