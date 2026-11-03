// Read-only game checks for native actions (see ActionExecutor.h).

#include "skyrim/ActionExecutor.h"

#include "skyrim/ActorTargeting.h"

#include <utility>

namespace chim {
    // Nothing is read until the bridge's game-thread task asks.
    ActionExecutor::ActionExecutor(GameState& argState) : memberState(argState) {}

    // A fixed empty list, not a setting: a capability is added only together with its handler.
    std::vector<std::string> ActionExecutor::capabilities() const {
        return {};
    }

    // The generation is compared first, so a load that has started since the claim always fails.
    bool ActionExecutor::loadCurrent(std::uint32_t argLoadGeneration) {
        return memberState.loadGeneration() == argLoadGeneration && memberState.gameLoaded() && !GameState::menusBlock();
    }

    // No source of server-known NPCs exists yet, so none is offered.
    std::vector<ActionBinding> ActionExecutor::knownBindings() {
        return {};
    }

    // The same order of checks as the dialogue capture: a dynamic or missing reference, a
    // non-actor or the player, then the actor's state, then its provenance. argOut is written
    // only on success.
    const char* ActionExecutor::loadedActor(std::uint32_t argRid, ActionBinding& argOut) {
        if ((argRid >> 24) == 0xFF) {
            return "DYNAMIC_REFERENCE";
        }
        auto* form = RE::TESForm::LookupByID(argRid);
        auto* actor = form ? form->As<RE::Actor>() : nullptr;
        if (!actor) {
            return "NOT_AN_ACTOR";
        }
        if (actor == RE::PlayerCharacter::GetSingleton()) {
            return "PLAYER";
        }
        if (actor->IsDead() || actor->IsDisabled() || actor->IsDeleted() || !actor->Is3DLoaded() || !actor->GetParentCell()) {
            return "NOT_AVAILABLE";
        }
        ReferenceProvenance provenance;
        if (const char* code = ActorTargeting::referenceProvenance(actor, provenance)) {
            return code;
        }
        argOut.rid = argRid;
        argOut.plugin = std::move(provenance.plugin);
        argOut.localFormId = provenance.localFormId;
        return nullptr;
    }

    // The bridge refuses every type without a capability before queueing a task, so this is
    // only a safe answer should that ever change.
    ActionExecution ActionExecutor::perform(const ActionCommand&) {
        return { ExecutionStatus::FAILED, "UNSUPPORTED_ACTION", "this client has no handler for the action type" };
    }
}
