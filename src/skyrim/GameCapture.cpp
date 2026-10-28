// Player-location reads, dialogue-target captures and reply presentation as bounded
// game-thread tasks (see GameCapture.h).

#include "skyrim/GameCapture.h"

#include "chat.h"
#include "core/DisplayText.h"
#include "skyrim/ActorTargeting.h"

#include <cmath>
#include <string_view>

namespace chim {
    namespace {
        // Presentation limits: the console line is bounded by the console's buffer,
        // the HUD notification is kept short. Longer text is cut with "...".
        constexpr std::size_t MAX_CONSOLE_BYTES = 900;
        constexpr std::size_t MAX_NOTIFICATION_BYTES = 150;

        // Builds a failed capture outcome with an allowlisted code and message.
        template <class Outcome>
        Outcome failure(const char* argCode, const char* argMessage) {
            Outcome outcome;
            outcome.errorCode = argCode;
            outcome.errorMessage = argMessage;
            return outcome;
        }
    }

    // ----- GameLocationSource -----

    // Both dependencies outlive the source (all are process-lifetime objects).
    GameLocationSource::GameLocationSource(GameState& argState, GameTaskDispatcher& argTasks) : memberState(argState), memberTasks(argTasks) {}

    // The game-thread task re-checks the generation copied at receipt before reading anything.
    CaptureOutcome GameLocationSource::capture(const LoadContext& argContext, std::chrono::milliseconds argWait) {
        using Outcome = CaptureOutcome;
        if (memberState.loadGeneration() != argContext.generation) {
            return failure<Outcome>("LOAD_CHANGED", "a game load started after the query was received");
        }
        if (!argContext.loaded || !memberState.gameLoaded()) {
            return failure<Outcome>("GAME_NOT_READY", "no game was loaded when the query was received");
        }
        // The game-thread task re-checks this generation before reading anything.
        const auto generation = argContext.generation;
        Outcome    outcome;
        switch (memberTasks.run([this, generation]() { return readPlayerLocation(generation); }, argWait, outcome)) {
        case GameTaskStatus::DONE:
            return outcome;
        case GameTaskStatus::BUSY:
            return failure<Outcome>("CAPTURE_BUSY", "an earlier game-thread task has not run yet");
        case GameTaskStatus::SCHEDULE_FAILED:
            return failure<Outcome>("INTERNAL_ERROR", "could not schedule the capture");
        case GameTaskStatus::THREW:
            return failure<Outcome>("INTERNAL_ERROR", "capture failed on the game thread");
        default:
            return failure<Outcome>("CAPTURE_TIMEOUT", "the game thread did not run the capture in time");
        }
    }

    // Generation, loaded flag and menus first; then the player's cell and a finite position.
    // Names are copied as text on this thread.
    CaptureOutcome GameLocationSource::readPlayerLocation(std::uint32_t argGeneration) const {
        using Outcome = CaptureOutcome;
        if (memberState.loadGeneration() != argGeneration) {
            return failure<Outcome>("LOAD_CHANGED", "a game load started after the query was received");
        }
        if (!memberState.gameLoaded()) {
            return failure<Outcome>("GAME_NOT_READY", "no game is loaded");
        }
        if (GameState::menusBlock()) {
            return failure<Outcome>("GAME_NOT_READY", "main menu or loading screen is open");
        }
        const auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell) {
            return failure<Outcome>("GAME_NOT_READY", "player is not in a cell");
        }
        const auto position = player->GetPosition();
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
            return failure<Outcome>("GAME_NOT_READY", "player position is not available");
        }

        Outcome outcome;
        auto&   loc = outcome.location;
        loc.cell = { cell->GetFormID(), ActorTargeting::formName(cell) };
        loc.interior = cell->IsInteriorCell();
        if (const auto* worldspace = player->GetWorldspace()) {
            loc.worldspace = FormRef{ worldspace->GetFormID(), ActorTargeting::formName(worldspace) };
        }
        if (const auto* location = player->GetCurrentLocation()) {
            loc.location = FormRef{ location->GetFormID(), ActorTargeting::formName(location) };
        }
        loc.x = position.x;
        loc.y = position.y;
        loc.z = position.z;
        loc.loadGeneration = argGeneration;
        return outcome;
    }

    // ----- GameDialogueSource -----

    // All dependencies outlive the source (all are process-lifetime objects).
    GameDialogueSource::GameDialogueSource(GameState& argState, GameContext& argContext, GameTaskDispatcher& argTasks, ChatTurnPresenter& argChat)
        : memberState(argState), memberContext(argContext), memberTasks(argTasks), memberChat(argChat) {}

    // The context revision is checked on the worker first, so a changed context never queues a task.
    SnapshotOutcome GameDialogueSource::captureTurn(const TurnFences& argFences, std::uint32_t argRid, std::chrono::milliseconds argWait) {
        using Outcome = SnapshotOutcome;
        if (!memberContext.isCurrent(argFences.contextRevision)) {
            return failure<Outcome>("CONTEXT_CHANGED", "the game context changed after the turn was received");
        }
        Outcome outcome;
        switch (memberTasks.run([this, argFences, argRid]() { return captureDialogue(argFences, argRid); }, argWait, outcome)) {
        case GameTaskStatus::DONE:
            return outcome;
        case GameTaskStatus::BUSY:
            return failure<Outcome>("CAPTURE_BUSY", "an earlier game-thread task has not run yet");
        case GameTaskStatus::SCHEDULE_FAILED:
            return failure<Outcome>("INTERNAL_ERROR", "could not schedule the capture");
        case GameTaskStatus::THREW:
            return failure<Outcome>("INTERNAL_ERROR", "capture failed on the game thread");
        default:
            return failure<Outcome>("CAPTURE_TIMEOUT", "the game thread did not run the capture in time");
        }
    }

    // A text-only reply uses the plain presentation claim.
    PresentOutcome GameDialogueSource::presentTurn(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
        const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
        std::chrono::milliseconds argWait) {
        return present(argFences, argRid, argExpected, argSpeaker, argText, argLocalDeadline, argWait, false);
    }

    // A voiced reply uses the voiced presentation claim.
    PresentOutcome GameDialogueSource::presentVoicedTurn(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
        const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
        std::chrono::milliseconds argWait) {
        return present(argFences, argRid, argExpected, argSpeaker, argText, argLocalDeadline, argWait, true);
    }

    // Display tags do not create an additional claim or speech delivery report.
    PresentOutcome GameDialogueSource::presentNarrationTurn(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
        const std::string& argSpeaker, const std::string& argText, const std::vector<DisplaySegment>& argSegments, bool argVoiced,
        std::chrono::steady_clock::time_point argLocalDeadline, std::chrono::milliseconds argWait) {
        if (!isChatTurn(argFences.turnId)) {
            return {false, false, "INTERNAL_ERROR"};
        }
        return present(argFences, argRid, argExpected, argSpeaker, argText, argLocalDeadline, argWait, argVoiced, false, argSegments);
    }

    // Subsequent line: retain the voice claim while still rechecking the target on the game thread.
    PresentOutcome GameDialogueSource::presentSegment(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
        const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
        std::chrono::milliseconds argWait) {
        return present(argFences, argRid, argExpected, argSpeaker, argText, argLocalDeadline, argWait, true, true);
    }

    // Paired narration stays in its owning chat; cumulative roles retain the existing voice claim and task guards.
    PresentOutcome GameDialogueSource::presentProgressiveNarration(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
        const std::string& argSpeaker, const std::string& argText, const std::vector<DisplaySegment>& argSegments, bool argContinuation,
        std::chrono::steady_clock::time_point argLocalDeadline, std::chrono::milliseconds argWait) {
        if (!isChatTurn(argFences.turnId) || !readNarrationDisplay(narrationDisplayJson(argSegments), argText)) {
            return {false, false, "INTERNAL_ERROR"};
        }
        return present(argFences, argRid, argExpected, argSpeaker, argText, argLocalDeadline, argWait, true, argContinuation, argSegments);
    }

    // Loaded game and no blocking Main Menu or loading screen, then the context
    // revision, then the turn revision.
    const char* GameDialogueSource::turnFenceFailure(const TurnFences& argFences) const {
        if (!memberState.gameLoaded() || GameState::menusBlock()) {
            return "GAME_NOT_READY";
        }
        if (!memberContext.isCurrent(argFences.contextRevision)) {
            return "CONTEXT_CHANGED";
        }
        if (memberContext.turnState(argFences.turnRevision) != TurnState::ACTIVE) {
            return "TURN_SUPERSEDED";
        }
        return nullptr;
    }

    // Only a superseded result is refined; every other reason is returned unchanged.
    const char* GameDialogueSource::presentFenceFailure(const TurnFences& argFences) const {
        const char* fence = turnFenceFailure(argFences);
        if (fence && std::string_view(fence) == "TURN_SUPERSEDED" && memberContext.turnState(argFences.turnRevision) == TurnState::CANCELLED) {
            return "CANCELLED";
        }
        return fence;
    }

    // Fences and chat ownership first, then the target checks in a fixed order, so
    // each failure reports the first allowlisted code that applies.
    SnapshotOutcome GameDialogueSource::captureDialogue(const TurnFences& argFences, std::uint32_t argRid) {
        using Outcome = SnapshotOutcome;
        if (const char* fence = turnFenceFailure(argFences)) {
            return failure<Outcome>(fence, "the turn is no longer current in this game context");
        }
        // A chat turn is captured only while its panel still owns it for this exact target.
        if (isChatTurn(argFences.turnId) && !memberChat.ownsTurn(argFences.turnId, argRid)) {
            return failure<Outcome>("TURN_SUPERSEDED", "the chat request was cancelled or its panel was closed");
        }
        auto*       player = RE::PlayerCharacter::GetSingleton();
        const auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell) {
            return failure<Outcome>("GAME_NOT_READY", "player is not in a cell");
        }
        if ((argRid >> 24) == 0xFF) {
            return failure<Outcome>("DYNAMIC_REFERENCE", "dynamic references have no stable provenance");
        }
        auto* form = RE::TESForm::LookupByID(argRid);
        if (!form || !form->AsReference()) {
            return failure<Outcome>("TARGET_NOT_FOUND", "no reference with this rid is loaded");
        }
        auto* actor = form->As<RE::Actor>();
        if (!actor) {
            return failure<Outcome>("TARGET_NOT_ACTOR", "the reference is not an actor");
        }
        if (actor == player) {
            return failure<Outcome>("TARGET_IS_PLAYER", "the player cannot be the dialogue target");
        }
        if (actor->IsDead()) {
            return failure<Outcome>("TARGET_DEAD", "the target is dead");
        }
        if (actor->IsDisabled() || actor->IsDeleted() || !actor->Is3DLoaded() || !actor->GetParentCell()) {
            return failure<Outcome>("TARGET_UNAVAILABLE", "the target is disabled, deleted or not loaded");
        }
        const auto distance = ActorTargeting::targetReach(player, actor);
        if (distance < 0.0f) {
            return failure<Outcome>("TARGET_UNAVAILABLE", "the target is not in the player's cell or is too far away");
        }
        Outcome outcome;
        auto&   snap = outcome.snapshot;
        if (const char* code = ActorTargeting::referenceProvenance(actor, snap.provenance)) {
            return failure<Outcome>(code, "the target reference has no unambiguous plugin provenance");
        }
        snap.rid = argRid;
        snap.name = ActorTargeting::textOrNull(actor->GetDisplayFullName());
        if (const auto* race = actor->GetRace()) {
            snap.race = ActorTargeting::formName(race);
        }
        if (const auto* base = actor->GetActorBase()) {
            const auto sex = base->GetSex();
            if (sex == RE::SEX::kMale) {
                snap.sex = "male";
            } else if (sex == RE::SEX::kFemale) {
                snap.sex = "female";
            }
            // Optional: the voice type's editor ID, copied as text on this thread. Read the
            // VTCK field directly: the pinned GetObjectVoiceType() is not engine-safe, because
            // MSVC places it two vtable slots after the engine's (0x4B, not 0x49).
            if (const auto* voiceType = base->voiceType) {
                const char* editorId = voiceType->GetFormEditorID();
                if (editorId && validVoiceType(editorId)) {
                    snap.voiceType = std::string(editorId);
                }
            }
        }
        snap.distance = distance;
        snap.playerName = ActorTargeting::textOrNull(player->GetDisplayFullName());
        snap.cell = { cell->GetFormID(), ActorTargeting::formName(cell) };
        snap.interior = cell->IsInteriorCell();
        if (const auto* location = player->GetCurrentLocation()) {
            snap.location = FormRef{ location->GetFormID(), ActorTargeting::formName(location) };
        }
        // Read the engine's existing pick independently of the listener. The local
        // smart pointer dies here; workers receive only bounded descriptive values.
        auto* pick = RE::CrosshairPickData::GetSingleton();
        const auto ref = pick ? pick->target.get() : RE::NiPointer<RE::TESObjectREFR>();
        if (ref && ref.get() != player && ref->GetFormID() != 0 && !ref->IsDisabled() && !ref->IsDeleted()
            && ref->Is3DLoaded() && ref->GetParentCell() == cell) {
            const auto* base = ref->GetBaseObject();
            const char* formType = nullptr;
            if (ref->As<RE::Actor>()) {
                formType = "actor";
            } else if (base) {
                switch (base->GetFormType()) {
                case RE::FormType::Door: formType = "door"; break;
                case RE::FormType::Container: formType = "container"; break;
                case RE::FormType::Weapon: formType = "weapon"; break;
                case RE::FormType::Activator: formType = "activator"; break;
                case RE::FormType::TalkingActivator: formType = "talking_activator"; break;
                case RE::FormType::Armor: formType = "armor"; break;
                case RE::FormType::Book: formType = "book"; break;
                case RE::FormType::Ingredient: formType = "ingredient"; break;
                case RE::FormType::Light: formType = "light"; break;
                case RE::FormType::Misc: formType = "misc"; break;
                case RE::FormType::Flora: formType = "flora"; break;
                case RE::FormType::Furniture: formType = "furniture"; break;
                case RE::FormType::Ammo: formType = "ammo"; break;
                case RE::FormType::KeyMaster: formType = "key"; break;
                case RE::FormType::AlchemyItem: formType = "alchemy_item"; break;
                case RE::FormType::SoulGem: formType = "soul_gem"; break;
                case RE::FormType::Static: formType = "static"; break;
                case RE::FormType::MovableStatic: formType = "movable_static"; break;
                case RE::FormType::Tree: formType = "tree"; break;
                default: break;
                }
            }
            if (formType) {
                const char* displayName = ref->GetDisplayFullName();
                std::size_t nameBytes = 0;
                while (displayName && nameBytes < 1024 && displayName[nameBytes] != '\0') {
                    ++nameBytes;
                }
                auto name = DisplayText::copy(displayName ? std::string_view(displayName, nameBytes) : std::string_view(), 256, true);
                snap.crosshairTarget = CrosshairTarget{ ref->GetFormID(), ActorTargeting::textOrNull(name.c_str()), formType };
            }
        }
        return outcome;
    }

    // The presentation cut-off is GameContext::claimPresentation(), taken under
    // the context mutex immediately before the native console/HUD calls: a
    // cancel, failure, newer turn, context change or disconnect applied to the
    // context before the claim refuses the turn; one applied after it cannot.
    // The window between claim and submission is only the two native calls,
    // made without the lock held. "presented" means the text was submitted to
    // the console and HUD queue, not that a frame showing it was rendered.
    PresentOutcome GameDialogueSource::presentDialogue(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
        const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argDeadline, bool argVoiced, bool argContinuation, const std::vector<DisplaySegment>& argSegments) {
        PresentOutcome outcome;
        const auto     refuse = [&outcome](const char* argReason) {
            outcome.reason = argReason;
            return outcome;
        };
        if (argContinuation) {
            if (!memberState.gameLoaded() || GameState::menusBlock() || !memberContext.voiceCurrent(argFences.contextRevision, argFences.turnRevision)) {
                return refuse("CONTEXT_CHANGED");
            }
        } else if (const char* fence = presentFenceFailure(argFences)) {
            return refuse(fence);
        }
        if (std::chrono::steady_clock::now() >= argDeadline) {
            return refuse("EXPIRED");
        }
        const auto* player = RE::PlayerCharacter::GetSingleton();
        auto*       form = RE::TESForm::LookupByID(argRid);
        auto*       actor = form ? form->As<RE::Actor>() : nullptr;
        if (!player || !actor || actor == player) {
            return refuse("TARGET_UNAVAILABLE");
        }
        // Availability first, in the same order as captureDialogue(), so the plugin file and
        // position are never read from a dead, disabled, deleted or unloaded reference. A
        // target that is both unavailable and changed is therefore reported as unavailable.
        if (actor->IsDead() || actor->IsDisabled() || actor->IsDeleted() || !actor->Is3DLoaded() || !actor->GetParentCell()) {
            return refuse("TARGET_UNAVAILABLE");
        }
        if (ActorTargeting::targetReach(player, actor) < 0.0f) {
            return refuse("TARGET_UNAVAILABLE");
        }
        ReferenceProvenance current;
        if (ActorTargeting::referenceProvenance(actor, current) != nullptr || DisplayText::asciiLower(current.plugin) != DisplayText::asciiLower(argExpected.plugin) ||
            current.localFormId != argExpected.localFormId) {
            return refuse("TARGET_CHANGED");
        }
        // A chat turn is shown only in the panel that owns it, never on the HUD.
        if (isChatTurn(argFences.turnId)) {
            return memberChat.present(argFences, argRid, argSpeaker, argText, argVoiced, argContinuation, argSegments);
        }
        const auto speaker = DisplayText::copy(argSpeaker, 128);
        const auto consoleLine = DisplayText::copy(speaker + ": " + argText, MAX_CONSOLE_BYTES);
        const auto notification = DisplayText::copy(speaker + ": " + argText, MAX_NOTIFICATION_BYTES);
        const auto claim = argVoiced ? memberContext.claimVoicedPresentation(argFences.contextRevision, argFences.turnRevision, argContinuation)
                                     : memberContext.claimPresentation(argFences.contextRevision, argFences.turnRevision);
        switch (claim) {
        case GameContext::Claim::CLAIMED:
            break;
        case GameContext::Claim::CONTEXT_CHANGED:
            return refuse("CONTEXT_CHANGED");
        case GameContext::Claim::SUPERSEDED:
            return refuse("TURN_SUPERSEDED");
        default:
            return refuse("CANCELLED");
        }
        if (auto* console = RE::ConsoleLog::GetSingleton()) {
            console->Print("%s", consoleLine.c_str());
        }
        RE::DebugNotification(notification.c_str(), nullptr, false);
        outcome.presented = true;
        return outcome;
    }

    // The checks run in a fixed order and only the last two have effects: the panel must
    // still own the turn before beginTurn() makes it active, and only then is it shown.
    PresentOutcome GameDialogueSource::presentNarratorText(const TurnFences& argFences, const NarratorTarget& argTarget,
        const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argDeadline) {
        if (memberContext.snapshot().instanceId != argFences.instanceId) {
            return {false, false, "CONTEXT_CHANGED"};
        }
        if (!memberState.gameLoaded() || GameState::blockingMenuOpen() || !memberContext.isCurrent(argFences.contextRevision)) {
            return {false, false, "CONTEXT_CHANGED"};
        }
        if (std::chrono::steady_clock::now() >= argDeadline) {
            return {false, false, "EXPIRED"};
        }
        if (!memberChat.ownsNarratorTurn(argFences.turnId, argTarget)) {
            return {false, false, "CANCELLED"};
        }
        if (!memberContext.beginTurn(argFences.turnRevision, argFences.contextRevision)) {
            return {false, false, "TURN_SUPERSEDED"};
        }
        return memberChat.presentNarrator(argFences, argTarget, argSpeaker, argText);
    }

    // Actor-free text claims the original current-load turn only in its exact owning panel.
    // The task owns every argument and cannot fall back to actor targeting or HUD output.
    PresentOutcome GameDialogueSource::presentNarratorTurn(const TurnFences& argFences, const NarratorTarget& argTarget,
        const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argDeadline, std::chrono::milliseconds argWait) {
        PresentOutcome outcome;
        const auto     present = [this, argFences, argTarget, argSpeaker, argText, argDeadline]() {
            return presentNarratorText(argFences, argTarget, argSpeaker, argText, argDeadline);
        };
        const auto status = memberTasks.run(present, argWait, outcome);
        switch (status) {
        case GameTaskStatus::DONE: return outcome;
        case GameTaskStatus::NOT_RUN: return {false, false, "PRESENT_TIMEOUT"};
        case GameTaskStatus::BUSY: return {false, false, "PRESENT_BUSY"};
        case GameTaskStatus::SCHEDULE_FAILED: return {false, false, "INTERNAL_ERROR"};
        default: return {false, true, {}};
        }
    }

    // The task copies every argument, so an abandoned task never reads the worker's
    // stack; the source itself lives for the whole process.
    PresentOutcome GameDialogueSource::present(const TurnFences& argFences, std::uint32_t argRid, const ReferenceProvenance& argExpected,
        const std::string& argSpeaker, const std::string& argText, std::chrono::steady_clock::time_point argLocalDeadline,
        std::chrono::milliseconds argWait, bool argVoiced, bool argContinuation, const std::vector<DisplaySegment>& argSegments) {
        PresentOutcome outcome;
        const auto     present = [this, argFences, argRid, argExpected, argSpeaker, argText, argLocalDeadline, argVoiced, argContinuation, argSegments]() {
            return presentDialogue(argFences, argRid, argExpected, argSpeaker, argText, argLocalDeadline, argVoiced, argContinuation, argSegments);
        };
        switch (memberTasks.run(present, argWait, outcome)) {
        case GameTaskStatus::DONE:
            return outcome;
        case GameTaskStatus::BUSY:
            outcome.reason = "PRESENT_BUSY";
            return outcome;
        case GameTaskStatus::SCHEDULE_FAILED:
            outcome.reason = "INTERNAL_ERROR";
            return outcome;
        case GameTaskStatus::NOT_RUN:
            // Abandoned before the game thread started it: it will never show anything.
            outcome.reason = "PRESENT_TIMEOUT";
            return outcome;
        default:
            // Started but unfinished, or threw part-way: whether anything was shown is unknown.
            outcome.unknown = true;
            return outcome;
        }
    }
}
