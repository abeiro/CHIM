// Enumerates Skyrim's effective spells without changing the actor or retaining engine pointers.
#include "skyrim/ActorSpells.h"

#include <Windows.h>
#include <cstring>
#include <unordered_set>

namespace chim {
    namespace {
        constexpr std::size_t SCAN_LIMIT = 1024;
        constexpr std::size_t SPELL_LIMIT = 128;
        constexpr std::size_t NAME_BYTES = 160;

        class OrdinarySpellVisitor final : public RE::Actor::ForEachSpellVisitor {
        public:
            // Skyrim visits the added, resolved base and race lists. Count every callback toward
            // the scan limit, then keep only castable ordinary spells with distinct runtime IDs.
            RE::BSContainer::ForEachResult Visit(RE::SpellItem* argSpell) override {
                using Result = RE::BSContainer::ForEachResult;
                if (++scanned > SCAN_LIMIT) {
                    reading.complete = false;
                    return Result::kStop;
                }
                if (!argSpell) {
                    reading.complete = false;
                    return Result::kContinue;
                }
                if (argSpell->GetSpellType() != RE::MagicSystem::SpellType::kSpell ||
                    argSpell->GetCastingType() == RE::MagicSystem::CastingType::kConstantEffect) {
                    return Result::kContinue;
                }
                const auto id = argSpell->GetFormID();
                if (id == 0) {
                    reading.complete = false;
                    return Result::kContinue;
                }
                if (!seen.insert(id).second) {
                    return Result::kContinue;
                }
                const auto* name = argSpell->GetName();
                const auto length = name ? strnlen(name, NAME_BYTES + 1) : 0;
                if (length == 0 || length > NAME_BYTES || std::string_view(name, length) == "<Missing Name>") {
                    reading.complete = false;
                    return Result::kContinue;
                }
                if (reading.spells.size() == SPELL_LIMIT) {
                    reading.complete = false;
                    return Result::kStop;
                }
                // The original file is only a description hint. A spell with no file still has its name.
                const auto* file = argSpell->GetFile(0);
                const bool skyrimOrigin = file && _stricmp(file->GetFilename().data(), "Skyrim.esm") == 0;
                reading.spells.push_back({id, std::string(name, length),
                    skyrimOrigin ? "Skyrim.esm" : ""});
                return Result::kContinue;
            }

            ActorSpellReading reading;

        private:
            std::size_t scanned = 0;
            std::unordered_set<RE::FormID> seen;
        };
    }

    std::optional<ActorSpellReading> ActorSpells::read(RE::Actor* argActor) {
        // The visitor ABI and stop semantics have been checked on AE 1.6.1170. Leave spell
        // knowledge unknown on other runtimes and when the game can no longer service the actor.
        if (REL::Module::get().version() != REL::Version{1, 6, 1170, 0}) {
            return std::nullopt;
        }
        const auto* main = RE::Main::GetSingleton();
        if (!main || main->threadID != ::GetCurrentThreadId() || !argActor || argActor->IsPlayerRef() ||
            argActor->IsDeleted() || argActor->IsDisabled() || argActor->IsDead() || !argActor->Is3DLoaded() ||
            !argActor->GetActorRuntimeData().currentProcess) {
            return std::nullopt;
        }
        const auto* base = argActor->GetActorBase();
        const auto* race = argActor->GetRace();
        if (!base || !race) {
            return std::nullopt;
        }
        OrdinarySpellVisitor visitor;
        // Leveled spell entries have not been qualified for completeness by the native probe.
        visitor.reading.complete = (!base->actorEffects || base->actorEffects->numlevSpells == 0) &&
            (!race->actorEffects || race->actorEffects->numlevSpells == 0);
        argActor->VisitSpells(visitor);
        return std::move(visitor.reading);
    }
}
