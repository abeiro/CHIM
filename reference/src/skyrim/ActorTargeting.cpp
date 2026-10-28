// Read-only form, provenance and reach queries for dialogue targets (see ActorTargeting.h).

#include "skyrim/ActorTargeting.h"

#include <cmath>

namespace chim {
    // An empty name is treated like a missing one.
    std::optional<std::string> ActorTargeting::formName(const RE::TESForm* argForm) {
        const char* name = argForm->GetName();
        if (!name || *name == '\0') {
            return std::nullopt;
        }
        return std::string(name);
    }

    // Copies the text only when it is present and non-empty.
    std::optional<std::string> ActorTargeting::textOrNull(const char* argText) {
        if (!argText || *argText == '\0') {
            return std::nullopt;
        }
        return std::string(argText);
    }

    // Dynamic references (FF) have no plugin. Otherwise the defining file's compile
    // index (light or regular) must match the form ID's index bits, and the file must
    // have a name; argOut is written only on success.
    const char* ActorTargeting::referenceProvenance(const RE::TESObjectREFR* argRef, ReferenceProvenance& argOut) {
        const auto formId = argRef->GetFormID();
        const auto modIndex = formId >> 24;
        if (modIndex == 0xFF) {
            return "DYNAMIC_REFERENCE";
        }
        const auto* file = argRef->GetFile(0);
        if (!file) {
            return "AMBIGUOUS_PROVENANCE";
        }
        std::uint32_t local = 0;
        if (modIndex == 0xFE) {
            if (!file->IsLight() || file->GetSmallFileCompileIndex() != ((formId >> 12) & 0xFFF)) {
                return "AMBIGUOUS_PROVENANCE";
            }
            local = formId & 0xFFF;
        } else {
            if (file->IsLight() || file->GetCompileIndex() != modIndex) {
                return "AMBIGUOUS_PROVENANCE";
            }
            local = formId & 0xFFFFFF;
        }
        const auto name = file->GetFilename();
        if (name.empty()) {
            return "AMBIGUOUS_PROVENANCE";
        }
        argOut.plugin = std::string(name);
        argOut.localFormId = local;
        return nullptr;
    }

    // A missing player cell, a different actor cell, a non-finite distance or one
    // beyond MAX_TARGET_DISTANCE all return -1.
    float ActorTargeting::targetReach(const RE::PlayerCharacter* argPlayer, const RE::Actor* argActor) {
        const auto* cell = argPlayer->GetParentCell();
        if (!cell || argActor->GetParentCell() != cell) {
            return -1.0f;
        }
        const auto distance = argPlayer->GetPosition().GetDistance(argActor->GetPosition());
        if (!std::isfinite(distance) || distance > MAX_TARGET_DISTANCE) {
            return -1.0f;
        }
        return distance;
    }
}
