// Reads an NPC base record's relationship records without changing them.
#include "skyrim/ActorRelationships.h"

#include "core/Text.h"

#include <algorithm>

namespace chim {
    namespace {
        // The load order slot (FF) the engine reserves for forms it creates while the game runs.
        constexpr RE::FormID RUNTIME_FORMS = 0xFF000000;
        // The levels as the record stores them: 0 Lover .. 8 Archnemesis; the rank is 4 minus the level.
        constexpr std::int32_t HIGHEST_RANK = 4;
        constexpr std::int32_t LOWEST_LEVEL = 8;
    }

    std::vector<ActorRelationship> ActorRelationships::readAll(const RE::TESNPC& argBase) {
        std::vector<ActorRelationship> read;
        const auto* relationships = argBase.relationships;
        if (!relationships) {
            return read;
        }
        for (const auto* relationship : *relationships) {
            if (read.size() >= MAX_RELATIONSHIPS) {
                break;
            }
            if (!relationship || relationship->IsDeleted() || !relationship->npc1 || !relationship->npc2) {
                continue;
            }
            // The record names this base in one member; the other member is the other NPC.
            const bool  first = relationship->npc1 == &argBase;
            const auto* other = first ? relationship->npc2 : relationship->npc1;
            if ((!first && relationship->npc2 != &argBase) || other == &argBase || other->GetFormID() >= RUNTIME_FORMS) {
                continue;
            }
            ActorRelationship entry;
            entry.otherBase = other->GetFormID();
            entry.otherName = Text::limit(Text::from(other->GetFullName()), MAX_TEXT_LENGTH);
            entry.role = first ? "child" : "parent";
            if (const auto* type = relationship->assocType) {
                const auto member = first ? RE::BGSAssociationType::Members::kChild : RE::BGSAssociationType::Members::kParent;
                const auto sex = other->GetSex() == RE::SEX::kFemale ? RE::BGSAssociationType::Sexes::kFemale : RE::BGSAssociationType::Sexes::kMale;
                entry.label = Text::limit(Text::from(type->associationLabels[member][sex].c_str()), MAX_TEXT_LENGTH);
                entry.family = type->flags.any(RE::BGSAssociationType::FLAGS::kFamily);
            }
            const auto level = std::clamp(static_cast<std::int32_t>(relationship->level.underlying()), 0, LOWEST_LEVEL);
            entry.rank = HIGHEST_RANK - level;
            read.push_back(std::move(entry));
        }
        return read;
    }
}
