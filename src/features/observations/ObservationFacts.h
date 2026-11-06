// Plain records of what the player handed to or took from a managed NPC, and of the weapons and
// spells the player equipped, grouped into batches. They hold copied values only, never game
// pointers, so they may leave the game thread. Nothing here proves who an NPC is to the server: every
// batch stays unqualified (authorityCaptured is false) and must never be sent in this form.

#pragma once

#include "features/saves/SaveSync.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // Who a participant was to the server when captured, copied from its registration in the same
    // registry snapshot and never looked up again. Captured evidence only: it does not qualify a batch.
    enum class ReferenceState { UNRESOLVED, PENDING_REGISTRATION, BOUND, PLAYER_ENDPOINT };
    struct CapturedReference {
        ReferenceState state = ReferenceState::UNRESOLVED;
        std::string    registrationOperationId;  // PENDING_REGISTRATION only
        std::string    bindingId;                // BOUND only, with the three fields below
        std::string    assignmentId;
        std::int64_t   assignmentRevision = 0;
        std::int64_t   characterId = 0;          // provenance copy; never an authority alone
        // UNRESOLVED only: not_registered, registration_terminal, registration_deferred,
        // predecessor_unsettled, other_load.
        std::string    unresolvedReason;

        bool operator==(const CapturedReference&) const = default;
    };

    // One actor taking part in a fact, as the game showed it at capture time. Equal slots only mean the
    // same raw values were seen; they do not prove the same character across a reused runtime FormID.
    struct ParticipantSlot {
        // The actor reference as ReferenceResolver::toRid writes it (8 uppercase hexadecimal digits).
        std::string   rid;
        // Plugin owning the reference and the FormID local to it; empty and 0 for run-time (FF) references.
        std::string   plugin;
        std::uint32_t localFormId = 0;
        // The actor's base record rid; empty when the game reported none.
        std::string   baseRid;
        // Display name seen at capture, cut to ObservationRecorder::MAX_NAME_BYTES when longer.
        std::string   name;
        bool          nameTruncated = false;
        // The participant's registration as captured with the fact. PLAYER_ENDPOINT is a role marker
        // only, not a complete reference (the player context revision has no client source yet).
        CapturedReference reference;

        bool operator==(const ParticipantSlot&) const = default;
    };

    // The item a fact is about. It names the base record only; the unique ID is the number the event
    // carried for extra data and is kept as observed, never as a stable identity of one stack.
    struct ItemIdentity {
        std::string   baseRid;
        // Plugin owning the base record and the FormID local to it; empty and 0 for run-time forms.
        std::string   plugin;
        std::uint32_t localFormId = 0;
        std::string   name;
        bool          nameTruncated = false;
        // 0 when the event carried none.
        std::uint16_t observedUniqueId = 0;

        bool operator==(const ItemIdentity&) const = default;
    };

    // Which way one transfer went. Kept per fact: a batch may hold gives and takes in the order they happened.
    enum class TransferDirection {
        PLAYER_TO_NPC,
        NPC_TO_PLAYER,
    };

    // One container change between the player and a managed NPC: count items left from and reached to.
    // Each fact is kept as it happened; nothing is netted, merged or turned into a carried total.
    struct TransferFact {
        ParticipantSlot   from;
        ParticipantSlot   to;
        TransferDirection direction = TransferDirection::PLAYER_TO_NPC;
        ItemIdentity      item;
        // Items moved by this one change; always positive.
        std::int32_t      count = 0;
        // Set by the recorder when the fact is accepted; 0 before that.
        std::int64_t      captureSeq = 0;
        // In-game time (SaveState::currentGamets) and real time (ContextEvents::currentGametm) at capture.
        std::int64_t      gamets = 0;
        std::int64_t      gametm = 0;
    };

    // What kind of thing the player equipped. Spells are known spells in a hand, not carried items.
    enum class EquipItemKind {
        WEAPON,
        SPELL,
    };

    // The player equipping or unequipping one weapon or spell. The event names no hand, so none is kept.
    struct EquipFact {
        ParticipantSlot actor;
        ItemIdentity    item;
        EquipItemKind   itemKind = EquipItemKind::WEAPON;
        bool            equipped = false;
        std::int64_t    captureSeq = 0;
        std::int64_t    gamets = 0;
        std::int64_t    gametm = 0;
    };

    // What a batch carries: one window of transfers with the same two actors, or one equip change.
    enum class ObservationKind {
        TRANSFER,
        EQUIP,
    };

    // Facts this load lost since the previous batch was taken, so a gap is stated rather than hidden.
    // Both counts stop at their maximum instead of wrapping.
    struct ObservationGap {
        // Refused because ObservationRecorder::MAX_CLOSED_BATCHES batches were already waiting.
        std::uint32_t queueFull = 0;
        // Accepted, then thrown away unsent because the load stopped being ready.
        std::uint32_t discardedUnsent = 0;

        bool operator==(const ObservationGap&) const = default;
    };

    // A closed group of facts with its own operation ID. Its contents never change after closing, and a
    // refused or uncertain batch is never regrouped under another ID.
    struct ObservationBatch {
        // Random UUID given when the batch closed.
        std::string                operationId;
        ConfirmedLoadOrigin        origin;
        ObservationKind            kind = ObservationKind::TRANSFER;
        // In capture order; empty for an equip batch.
        std::vector<TransferFact>  transfers;
        // Set only for an equip batch.
        std::optional<EquipFact>   equip;
        // Sequence numbers of the first and last fact; consecutive within one batch.
        std::int64_t               firstSeq = 0;
        std::int64_t               lastSeq = 0;
        ObservationGap             gapBefore;
        // False for every batch this recorder makes: the participants were not tied to their server
        // registration when captured, and no later lookup may add that. A sender must refuse such a batch.
        bool                       authorityCaptured = false;
    };
}
