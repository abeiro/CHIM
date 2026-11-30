// Raw actor position samples. See ActorPosition.h.

#include "skyrim/ActorPosition.h"

#include "features/references/ReferenceResolver.h"

#include <array>
#include <cmath>

namespace chim {
    namespace {
        // Procedure names in PACKAGE_PROCEDURE_TYPE order (0 to 38), as the Creation Kit shows them.
        constexpr std::array<std::string_view, 39> PROCEDURE_NAMES = {
            "Find", "Follow", "Escort", "Eat", "Sleep", "Wander", "Travel", "Accompany", "UseItemAt", "Ambush",
            "FleeNotCombat", "CastMagic", "Sandbox", "Patrol", "Guard", "Dialogue", "UseWeapon", "Find2", "Package",
            "PackageTemplate", "Activate", "Alarm", "Flee", "Trespass", "Spectator", "ReactToDead", "GetUpFromChairBed",
            "DoNothing", "InGameDialogue", "Surface", "SearchForAttacker", "AvoidPlayer", "ReactToDestroyedObject",
            "ReactToGrenadeOrMine", "StealWarning", "PickPocketWarning", "MovementBlocked", "VampireFeed", "Cannibal",
        };

        // True for the two values a package built from a Creation Kit template reports as its own type:
        // they say how the package is made, not what it does.
        bool isTemplateType(RE::PACKAGE_PROCEDURE_TYPE argType) {
            return argType == RE::PACKAGE_PROCEDURE_TYPE::kPackage || argType == RE::PACKAGE_PROCEDURE_TYPE::kPackageTemplate;
        }

        // What a package does. A package made from a template reports kPackage as its type, so the
        // procedure the engine resolved for it (procedureType) is used, then its template's, and only
        // when neither names a real procedure the type it reports.
        RE::PACKAGE_PROCEDURE_TYPE procedureOf(const RE::TESPackage& argPackage) {
            const auto own = argPackage.packData.packType.get();
            if (!isTemplateType(own)) {
                return own;
            }
            const auto resolved = argPackage.procedureType.get();
            if (!isTemplateType(resolved) && resolved != RE::PACKAGE_PROCEDURE_TYPE::kNone) {
                return resolved;
            }
            const auto* custom = argPackage.data ? skyrim_cast<const RE::TESCustomPackageData*>(argPackage.data) : nullptr;
            const auto* parent = custom ? custom->templateParent : nullptr;
            if (parent) {
                const auto fromTemplate = parent->procedureType.get();
                if (!isTemplateType(fromTemplate) && fromTemplate != RE::PACKAGE_PROCEDURE_TYPE::kNone) {
                    return fromTemplate;
                }
            }
            return own;
        }

        // Returns the rid of argForm, or null when there is none.
        nlohmann::json ridOf(const RE::TESForm* argForm) {
            return argForm ? nlohmann::json(ReferenceResolver::toRid(argForm->GetFormID())) : nlohmann::json();
        }
    }

    nlohmann::json ActorPosition::read(const RE::Actor& argActor, std::int64_t argGamets) {
        // 1. The cell: the live parent cell while the actor is in a loaded cell, else the cell the
        //    save keeps for it, so unloaded persistent NPCs are placed too.
        // 2. Indoors there is no worldspace; the server then relies on the reported location.
        const auto* cell = argActor.GetParentCell();
        if (!cell) {
            cell = argActor.GetSaveParentCell();
        }
        const bool interior = cell && cell->IsInteriorCell();
        const auto* worldspace = interior ? nullptr : argActor.GetWorldspace();
        const auto  position = argActor.GetPosition();

        nlohmann::json sample = {
            {"rid", ReferenceResolver::toRid(argActor.GetFormID())},
            {"gamets", argGamets},
            {"loaded", argActor.Is3DLoaded()},
            {"interior", interior},
            {"worldspace_rid", ridOf(worldspace)},
            {"cell_rid", ridOf(cell)},
            {"location_rid", ridOf(argActor.GetCurrentLocation())},
            {"x", position.x},
            {"y", position.y},
            {"z", position.z},
            {"package", nullptr},
        };
        if (const auto* package = argActor.GetCurrentPackage()) {
            const auto procedure = procedureName(procedureOf(*package));
            // The editor ID is in memory only when a plugin keeps it (po3 Tweaks and the like).
            const std::string editorId = package->GetFormEditorID();
            sample["package"] = {
                {"rid", ReferenceResolver::toRid(package->GetFormID())},
                {"procedure", procedure.empty() ? nlohmann::json() : nlohmann::json(std::string(procedure))},
                {"editor_id", editorId.empty() ? nlohmann::json() : nlohmann::json(editorId)},
            };
        }
        return sample;
    }

    nlohmann::json ActorPosition::mapPosition(const RE::Actor& argActor) {
        // Only a loaded outdoor cell has coordinates that mean something on a map; an interior's
        // x/y are local to its cell.
        const auto* cell = argActor.GetParentCell();
        if (!cell || cell->IsInteriorCell()) {
            return nullptr;
        }
        const auto* worldspace = argActor.GetWorldspace();
        const auto  position = argActor.GetPosition();
        if (!worldspace || !std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
            return nullptr;
        }
        return {{"worldspace_rid", ReferenceResolver::toRid(worldspace->GetFormID())}, {"x", position.x}, {"y", position.y}, {"z", position.z}};
    }

    std::string_view ActorPosition::procedureName(RE::PACKAGE_PROCEDURE_TYPE argProcedure) {
        // kNone and the unnamed values above Cannibal have no name.
        const auto index = static_cast<std::int32_t>(argProcedure);
        if (index < 0 || index >= static_cast<std::int32_t>(PROCEDURE_NAMES.size())) {
            return {};
        }
        return PROCEDURE_NAMES[static_cast<std::size_t>(index)];
    }
}
