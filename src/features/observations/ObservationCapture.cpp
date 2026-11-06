// Game-thread capture of transfer and equip facts. See ObservationCapture.h.

#include "features/observations/ObservationCapture.h"

#include "core/AgentRegistry.h"
#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "features/context/ContextEvents.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"

#include <bit>
#include <iterator>
#include <limits>
#include <utility>

namespace chim {
    namespace {
        // Log names of ObservationCapture::SkipReason, in the same order.
        constexpr const char* SKIP_REASON_NAMES[] = {"stale_epoch", "origin_unavailable", "loading_screen", "no_player", "no_player_endpoint",
            "unknown_holder", "not_managed", "invalid_count", "unknown_item", "not_player_equip", "unsupported_item", "recorder_refused"};

        // Log name of a recorder refusal.
        const char* resultName(ObservationRecorder::RecordResult argResult) {
            switch (argResult) {
            case ObservationRecorder::RecordResult::ACCEPTED:
                return "accepted";
            case ObservationRecorder::RecordResult::MALFORMED_ORIGIN:
                return "malformed_origin";
            case ObservationRecorder::RecordResult::STALE_ORIGIN:
                return "stale_origin";
            case ObservationRecorder::RecordResult::CONTRADICTORY_ORIGIN:
                return "contradictory_origin";
            case ObservationRecorder::RecordResult::BLOCKED:
                return "blocked";
            case ObservationRecorder::RecordResult::MALFORMED_FACT:
                return "malformed_fact";
            case ObservationRecorder::RecordResult::QUEUE_FULL:
                return "queue_full";
            case ObservationRecorder::RecordResult::SEQUENCE_EXHAUSTED:
                return "sequence_exhausted";
            }
            return "unknown";
        }

        // The FormID local to its plugin (load order digits zeroed, FE xxx for light plugins); 0 when
        // no plugin owns the form.
        std::uint32_t localFormIdOf(RE::FormID argFormId, const std::string& argPlugin) {
            if (argPlugin.empty()) {
                return 0;
            }
            return (argFormId >> 24) == 0xFE ? argFormId & 0xFFF : argFormId & 0xFFFFFF;
        }
    }

    void ObservationCapture::onContainerChanged(std::uint64_t argOriginEpoch, RE::FormID argOldHolder, RE::FormID argNewHolder,
        RE::FormID argBaseObject, std::int32_t argCount, std::uint16_t argUniqueId) {
        // The load is checked first, so a change from an old game never reaches the recorder.
        const auto origin = currentOrigin(argOriginEpoch);
        if (!origin) {
            return;
        }
        if (argCount <= 0) {
            noteSkip(SkipReason::INVALID_COUNT);
            return;
        }
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            noteSkip(SkipReason::NO_PLAYER);
            return;
        }

        // Exactly one holder must be the player: pick-ups, drops and NPC-to-NPC moves are not kept.
        const auto playerId = player->GetFormID();
        if (argOldHolder == 0 || argNewHolder == 0 || argOldHolder == argNewHolder) {
            noteSkip(SkipReason::UNKNOWN_HOLDER);
            return;
        }
        const bool fromPlayer = argOldHolder == playerId;
        if (fromPlayer == (argNewHolder == playerId)) {
            noteSkip(SkipReason::NO_PLAYER_ENDPOINT);
            return;
        }
        const auto* npc = ReferenceResolver::findActor(fromPlayer ? argNewHolder : argOldHolder);
        if (!npc) {
            noteSkip(SkipReason::UNKNOWN_HOLDER);
            return;
        }

        // MANAGED, or SENT with an open operation of this load, only narrows what is kept locally. Who
        // the NPC is to the server is copied from the same registry snapshot as the reference below and
        // never looked up again; the batch stays unqualified either way.
        auto npcSlot = readParticipant(*npc);
        const auto agent = AgentRegistry::get().find(npcSlot.rid);
        const auto* operation = agent && agent->registration ? &*agent->registration : nullptr;
        const bool  pending = agent && agent->state == Agent::State::SENT && operation && !operation->isTerminal() && operation->origin == *origin;
        if (!agent || (agent->state != Agent::State::MANAGED && !pending)) {
            noteSkip(SkipReason::NOT_MANAGED);
            return;
        }
        auto& reference = npcSlot.reference;
        if (agent->predecessorUnsettled) {
            reference.unresolvedReason = "predecessor_unsettled";
        } else if (!operation) {
            reference.unresolvedReason = "not_registered";
        } else if (!(operation->origin == *origin)) {
            reference.unresolvedReason = "other_load";
        } else if (ReferenceResolver::isRuntimeForm(npc->GetFormID()) && agent->deferredRename && !operation->isTerminal()) {
            // Defensive: checkRenames replaces a runtime agent instead of deferring its rename.
            reference.unresolvedReason = "registration_deferred";
        } else if (operation->state == RegistrationOperation::State::MANAGED) {
            reference.state = ReferenceState::BOUND;
            reference.bindingId = operation->bindingId;
            reference.assignmentId = operation->assignmentId;
            reference.assignmentRevision = operation->assignmentRevision;
            reference.characterId = operation->characterId;
        } else if (!operation->isTerminal()) {
            reference.state = ReferenceState::PENDING_REGISTRATION;
            reference.registrationOperationId = operation->operationId;
        } else {
            reference.unresolvedReason = "registration_terminal";
        }
        auto item = readItem(RE::TESForm::LookupByID(argBaseObject), argUniqueId);
        if (!item) {
            noteSkip(SkipReason::UNKNOWN_ITEM);
            return;
        }

        TransferFact fact;
        if (fromPlayer) {
            fact.direction = TransferDirection::PLAYER_TO_NPC;
            fact.from = readParticipant(*player);
            fact.from.reference.state = ReferenceState::PLAYER_ENDPOINT;
            fact.to = std::move(npcSlot);
        } else {
            fact.direction = TransferDirection::NPC_TO_PLAYER;
            fact.from = std::move(npcSlot);
            fact.to = readParticipant(*player);
            fact.to.reference.state = ReferenceState::PLAYER_ENDPOINT;
        }
        fact.item = std::move(*item);
        fact.count = argCount;
        fact.gamets = SaveState::currentGamets();
        fact.gametm = ContextEvents::currentGametm();
        const auto result = recorder.recordTransfer(*origin, std::move(fact), ObservationRecorder::Clock::now());
        if (result != ObservationRecorder::RecordResult::ACCEPTED) {
            noteSkip(SkipReason::RECORDER_REFUSED, resultName(result));
        }
    }

    void ObservationCapture::onEquip(std::uint64_t argOriginEpoch, RE::FormID argActor, RE::FormID argBaseObject, std::uint16_t argUniqueId,
        bool argEquipped) {
        // Outfits change while a save loads; those changes are noise, not something the player did.
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            noteSkip(SkipReason::NO_PLAYER);
            return;
        }
        if (argActor != player->GetFormID()) {
            noteSkip(SkipReason::NOT_PLAYER_EQUIP);
            return;
        }
        auto* ui = RE::UI::GetSingleton();
        if (!ui || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
            noteSkip(SkipReason::LOADING_SCREEN);
            return;
        }
        const auto origin = currentOrigin(argOriginEpoch);
        if (!origin) {
            return;
        }

        // A weapon, or a spell of the ordinary kind; scrolls have their own form type, and powers,
        // lesser powers and voice powers have their own spell types. Shouts and armour are not kept.
        const auto* form = RE::TESForm::LookupByID(argBaseObject);
        if (!form) {
            noteSkip(SkipReason::UNKNOWN_ITEM);
            return;
        }
        EquipItemKind kind = EquipItemKind::WEAPON;
        if (form->GetFormType() == RE::FormType::Weapon) {
            kind = EquipItemKind::WEAPON;
        } else if (const auto* spell = form->As<RE::SpellItem>();
                   spell && form->GetFormType() == RE::FormType::Spell && spell->GetSpellType() == RE::MagicSystem::SpellType::kSpell) {
            kind = EquipItemKind::SPELL;
        } else {
            noteSkip(SkipReason::UNSUPPORTED_ITEM);
            return;
        }

        EquipFact fact;
        fact.actor = readParticipant(*player);
        fact.actor.reference.state = ReferenceState::PLAYER_ENDPOINT;
        fact.item = std::move(*readItem(form, argUniqueId));
        fact.itemKind = kind;
        fact.equipped = argEquipped;
        fact.gamets = SaveState::currentGamets();
        fact.gametm = ContextEvents::currentGametm();
        const auto result = recorder.recordEquip(*origin, std::move(fact));
        if (result != ObservationRecorder::RecordResult::ACCEPTED) {
            noteSkip(SkipReason::RECORDER_REFUSED, resultName(result));
        }
    }

    void ObservationCapture::flushDue(ObservationRecorder::Clock::time_point argNow) {
        // The recorder compares this with the load it serves: a newer epoch drops old work, a lost
        // origin drops unsent facts, and only the served load's due window closes.
        const auto epoch = LoadEpoch::current();
        const auto origin = epoch == 0 ? std::nullopt : SaveState::confirmedOrigin(epoch);
        recorder.closeDueWindow(epoch, origin, argNow);
    }

    ObservationRecorder::SequenceAllocation ObservationCapture::allocateSnapshotSequence(const ConfirmedLoadOrigin& argOrigin) {
        // The origin is read again here, so a caller holding an old copy can neither adopt nor block a load
        // in the recorder. Nothing else is rebound: the one recorder and its sequence stay as they are.
        const auto current = SaveState::confirmedOrigin(argOrigin.localEpoch);
        if (!current || *current != argOrigin) {
            return {ObservationRecorder::RecordResult::STALE_ORIGIN, 0};
        }
        // BLOCKED alone does not say why; the recorder's block reason keeps a repeated exhaustion apart
        // from a repeated contradiction.
        auto allocation = recorder.allocateSnapshotSequence(argOrigin);
        if (allocation.result == ObservationRecorder::RecordResult::BLOCKED) {
            allocation.result = recorder.blockReason() == ObservationRecorder::BlockReason::SEQUENCE_EXHAUSTED
                                    ? ObservationRecorder::RecordResult::SEQUENCE_EXHAUSTED
                                    : ObservationRecorder::RecordResult::CONTRADICTORY_ORIGIN;
        }
        return allocation;
    }

    std::optional<ConfirmedLoadOrigin> ObservationCapture::currentOrigin(std::uint64_t argOriginEpoch) {
        // Epoch 0 means the load was not ready when the event arrived, so the fact is not part of any
        // confirmed load. A task queued in an earlier game must not touch the recorder at all, not even
        // to report a lost origin, because that report would then be about the newer game's work.
        if (argOriginEpoch == 0 || argOriginEpoch != LoadEpoch::current()) {
            noteSkip(SkipReason::STALE_EPOCH);
            return std::nullopt;
        }
        auto origin = SaveState::confirmedOrigin(argOriginEpoch);
        if (!origin) {
            recorder.onOriginUnavailable(argOriginEpoch);
            noteSkip(SkipReason::ORIGIN_UNAVAILABLE);
        }
        return origin;
    }

    ParticipantSlot ObservationCapture::readParticipant(const RE::Actor& argActor) {
        // Raw values as the game shows them now; the recorder bounds the name and checks the rest.
        ParticipantSlot slot;
        const auto      formId = argActor.GetFormID();
        slot.rid = ReferenceResolver::toRid(formId);
        slot.plugin = ReferenceResolver::owningPlugin(formId);
        slot.localFormId = localFormIdOf(formId, slot.plugin);
        if (const auto* base = argActor.GetActorBase()) {
            slot.baseRid = ReferenceResolver::toRid(base->GetFormID());
        }
        slot.name = Text::from(argActor.GetName());
        return slot;
    }

    std::optional<ItemIdentity> ObservationCapture::readItem(const RE::TESForm* argForm, std::uint16_t argUniqueId) {
        // Only the base record is named; the unique ID is kept as the event gave it.
        if (!argForm) {
            return std::nullopt;
        }
        ItemIdentity item;
        const auto   formId = argForm->GetFormID();
        item.baseRid = ReferenceResolver::toRid(formId);
        item.plugin = ReferenceResolver::owningPlugin(formId);
        item.localFormId = localFormIdOf(formId, item.plugin);
        item.name = Text::from(argForm->GetName());
        item.observedUniqueId = argUniqueId;
        return item;
    }

    void ObservationCapture::noteSkip(SkipReason argReason, const char* argDetail) {
        // Power-of-two counts give at most 64 lines per reason for the whole session.
        static_assert(std::size(SKIP_REASON_NAMES) == static_cast<std::size_t>(SkipReason::COUNT));
        auto& count = skipCounts[static_cast<std::size_t>(argReason)];
        if (count == std::numeric_limits<std::uint64_t>::max()) {
            return;
        }
        ++count;
        if (std::has_single_bit(count)) {
            spdlog::info("observation_skipped reason={}{}{} count={}", SKIP_REASON_NAMES[static_cast<std::size_t>(argReason)], *argDetail ? ":" : "",
                argDetail, count);
        }
    }
}
