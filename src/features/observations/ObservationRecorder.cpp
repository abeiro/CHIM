// Observation sequencing and batching. See ObservationRecorder.h.

#include "features/observations/ObservationRecorder.h"

#include "core/Text.h"
#include "core/Uuid.h"

#include <limits>
#include <utility>

namespace chim {
    namespace {
        // Adds argAmount to argCounter, stopping at the type's maximum instead of wrapping.
        template <typename Counter>
        void addSaturating(Counter& argCounter, std::uint64_t argAmount) {
            constexpr auto MAXIMUM = static_cast<std::uint64_t>(std::numeric_limits<Counter>::max());
            const auto     current = static_cast<std::uint64_t>(argCounter);
            argCounter = static_cast<Counter>(argAmount >= MAXIMUM - current ? MAXIMUM : current + argAmount);
        }

        // True for exactly RID_LENGTH uppercase hexadecimal digits, as ReferenceResolver::toRid writes them.
        bool isRid(const std::string& argText) {
            if (argText.size() != ObservationRecorder::RID_LENGTH) {
                return false;
            }
            for (const char character : argText) {
                if (!((character >= '0' && character <= '9') || (character >= 'A' && character <= 'F'))) {
                    return false;
                }
            }
            return true;
        }
    }

    ObservationRecorder::RecordResult ObservationRecorder::recordTransfer(const ConfirmedLoadOrigin& argOrigin, TransferFact argFact,
        Clock::time_point argNow) {
        // The load is checked first, then the fact; nothing below runs for a refused one.
        const auto admission = admitOrigin(argOrigin);
        if (admission != RecordResult::ACCEPTED) {
            return admission;
        }
        if (argFact.count <= 0 || !normalizeSlot(argFact.from) || !normalizeSlot(argFact.to) || argFact.from.rid == argFact.to.rid ||
            !normalizeItem(argFact.item)) {
            addSaturating(totals.malformedFact, 1);
            return RecordResult::MALFORMED_FACT;
        }

        // A window takes the same two actors in either direction, for under a second, up to its bound.
        // A clock reading earlier than the window's start counts as inside it.
        bool joins = false;
        if (window) {
            const auto& first = window->facts.front();
            const bool  samePair = (first.from == argFact.from && first.to == argFact.to) || (first.from == argFact.to && first.to == argFact.from);
            joins = samePair && window->facts.size() < MAX_WINDOW_FACTS && argNow - window->openedAt < WINDOW_LENGTH;
        }

        // Capacity and the sequence are both checked before a number is used, so a refusal leaves no gap
        // in the sequence; the refusal is stated in the next batch's gap record instead.
        if (window && !joins && closedBatches.size() >= MAX_CLOSED_BATCHES) {
            addSaturating(totals.queueFull, 1);
            addSaturating(pendingGap.queueFull, 1);
            return RecordResult::QUEUE_FULL;
        }
        if (lastSeq == std::numeric_limits<std::int64_t>::max()) {
            block(BlockReason::SEQUENCE_EXHAUSTED, servedOrigin->localEpoch);
            addSaturating(totals.sequenceExhausted, 1);
            return RecordResult::SEQUENCE_EXHAUSTED;
        }
        if (window && !joins) {
            closeWindow();
        }
        argFact.captureSeq = ++lastSeq;
        if (!window) {
            window = OpenWindow{{}, argNow};
            window->facts.reserve(MAX_WINDOW_FACTS);
        }
        window->facts.push_back(std::move(argFact));
        addSaturating(totals.acceptedFacts, 1);
        return RecordResult::ACCEPTED;
    }

    ObservationRecorder::RecordResult ObservationRecorder::recordEquip(const ConfirmedLoadOrigin& argOrigin, EquipFact argFact) {
        // An equip change is its own batch and ends any transfer window, so it needs room for both.
        const auto admission = admitOrigin(argOrigin);
        if (admission != RecordResult::ACCEPTED) {
            return admission;
        }
        if ((argFact.itemKind != EquipItemKind::WEAPON && argFact.itemKind != EquipItemKind::SPELL) || !normalizeSlot(argFact.actor) ||
            !normalizeItem(argFact.item)) {
            addSaturating(totals.malformedFact, 1);
            return RecordResult::MALFORMED_FACT;
        }
        const std::size_t needed = (window ? 1 : 0) + 1;
        if (closedBatches.size() + needed > MAX_CLOSED_BATCHES) {
            addSaturating(totals.queueFull, 1);
            addSaturating(pendingGap.queueFull, 1);
            return RecordResult::QUEUE_FULL;
        }
        if (lastSeq == std::numeric_limits<std::int64_t>::max()) {
            block(BlockReason::SEQUENCE_EXHAUSTED, servedOrigin->localEpoch);
            addSaturating(totals.sequenceExhausted, 1);
            return RecordResult::SEQUENCE_EXHAUSTED;
        }
        if (window) {
            closeWindow();
        }

        argFact.captureSeq = ++lastSeq;
        ObservationBatch batch;
        batch.operationId = Uuid::random();
        batch.origin = *servedOrigin;
        batch.kind = ObservationKind::EQUIP;
        batch.firstSeq = argFact.captureSeq;
        batch.lastSeq = argFact.captureSeq;
        batch.equip = std::move(argFact);
        batch.gapBefore = std::exchange(pendingGap, ObservationGap{});
        closedBatches.push_back(std::move(batch));
        addSaturating(totals.acceptedFacts, 1);
        return RecordResult::ACCEPTED;
    }

    ObservationRecorder::SequenceAllocation ObservationRecorder::allocateSnapshotSequence(const ConfirmedLoadOrigin& argOrigin) {
        // An inventory read takes its number from the same sequence as the facts, after the open window
        // closes, so every transfer numbered before the read sits in an earlier batch.
        const auto admission = admitOrigin(argOrigin);
        if (admission != RecordResult::ACCEPTED) {
            return {admission, 0};
        }
        if (window && closedBatches.size() >= MAX_CLOSED_BATCHES) {
            addSaturating(totals.queueFull, 1);
            return {RecordResult::QUEUE_FULL, 0};
        }
        if (lastSeq == std::numeric_limits<std::int64_t>::max()) {
            block(BlockReason::SEQUENCE_EXHAUSTED, servedOrigin->localEpoch);
            addSaturating(totals.sequenceExhausted, 1);
            return {RecordResult::SEQUENCE_EXHAUSTED, 0};
        }
        if (window) {
            closeWindow();
        }
        addSaturating(totals.snapshotSequences, 1);
        return {RecordResult::ACCEPTED, ++lastSeq};
    }

    void ObservationRecorder::onOriginUnavailable(std::uint64_t argExpectedEpoch) {
        // Only the served load, and only while its epoch is still the newest seen: a late call from an
        // old epoch must not touch newer work.
        if (servedOrigin && argExpectedEpoch != 0 && servedOrigin->localEpoch == argExpectedEpoch && argExpectedEpoch == newestEpoch) {
            discardWork(false);
        }
    }

    void ObservationRecorder::closeDueWindow(std::uint64_t argCurrentEpoch, const std::optional<ConfirmedLoadOrigin>& argCurrent,
        Clock::time_point argNow) {
        // A full window waits in place when the queue has no room; facts that cannot join it are refused.
        if (!followCurrentEpoch(argCurrentEpoch, argCurrent)) {
            return;
        }
        if (window && argNow - window->openedAt >= WINDOW_LENGTH && closedBatches.size() < MAX_CLOSED_BATCHES) {
            closeWindow();
        }
    }

    std::optional<ObservationBatch> ObservationRecorder::takeNextBatch(std::uint64_t argCurrentEpoch,
        const std::optional<ConfirmedLoadOrigin>& argCurrent, Clock::time_point argNow) {
        // One batch at a time: the next one waits until the one out has a final outcome.
        if (!followCurrentEpoch(argCurrentEpoch, argCurrent) || batchOutId) {
            return std::nullopt;
        }
        if (window && argNow - window->openedAt >= WINDOW_LENGTH && closedBatches.size() < MAX_CLOSED_BATCHES) {
            closeWindow();
        }
        if (closedBatches.empty()) {
            return std::nullopt;
        }
        auto batch = std::move(closedBatches.front());
        closedBatches.pop_front();
        batchOutId = batch.operationId;
        return batch;
    }

    bool ObservationRecorder::finishBatch(const std::string& argOperationId, BatchOutcome argOutcome) {
        // The outcome is only counted: the batch is never queued again, whatever the answer was.
        if (!batchOutId || *batchOutId != argOperationId) {
            addSaturating(totals.unknownFinish, 1);
            return false;
        }
        batchOutId.reset();
        switch (argOutcome) {
        case BatchOutcome::ACCEPTED:
            addSaturating(totals.finishedAccepted, 1);
            break;
        case BatchOutcome::REJECTED:
            addSaturating(totals.finishedRejected, 1);
            break;
        case BatchOutcome::UNCERTAIN:
            addSaturating(totals.finishedUncertain, 1);
            break;
        }
        return true;
    }

    ObservationRecorder::RecordResult ObservationRecorder::admitOrigin(const ConfirmedLoadOrigin& argOrigin) {
        // Refusals that prove nothing about the served load (malformed, older, blocked) only count; they
        // change no origin, sequence or queue. The epoch floor never moves back, so a stale capture
        // cannot adopt or reopen an old load.
        if (argOrigin.localEpoch == 0 || argOrigin.loadGeneration <= 0 || argOrigin.playthroughId.empty() || argOrigin.clientLoadId.empty() ||
            argOrigin.playthroughId.size() > MAX_ORIGIN_ID_BYTES || argOrigin.clientLoadId.size() > MAX_ORIGIN_ID_BYTES) {
            addSaturating(totals.malformedOrigin, 1);
            return RecordResult::MALFORMED_ORIGIN;
        }
        if (argOrigin.localEpoch < newestEpoch) {
            addSaturating(totals.staleOrigin, 1);
            return RecordResult::STALE_ORIGIN;
        }
        if (blockedBy != BlockReason::NONE && argOrigin.localEpoch <= blockedThroughEpoch) {
            addSaturating(totals.blocked, 1);
            return RecordResult::BLOCKED;
        }

        // Same epoch as the served load: it must be exactly that load. The floor is never above the
        // served epoch here, because argOrigin is not older than the floor.
        if (servedOrigin && argOrigin.localEpoch == servedOrigin->localEpoch) {
            if (argOrigin == *servedOrigin) {
                return RecordResult::ACCEPTED;
            }
            block(BlockReason::CONTRADICTORY_ORIGIN, argOrigin.localEpoch);
            addSaturating(totals.contradictoryOrigin, 1);
            return RecordResult::CONTRADICTORY_ORIGIN;
        }

        // A newer epoch. Its own work starts clean either way; the old load's ID cannot come back.
        if (argOrigin.localEpoch > newestEpoch) {
            discardWork(true);
            newestEpoch = argOrigin.localEpoch;
        }
        if (servedOrigin && argOrigin.clientLoadId == servedOrigin->clientLoadId) {
            block(BlockReason::CONTRADICTORY_ORIGIN, argOrigin.localEpoch);
            addSaturating(totals.contradictoryOrigin, 1);
            return RecordResult::CONTRADICTORY_ORIGIN;
        }
        discardWork(true);
        servedOrigin = argOrigin;
        lastSeq = 0;
        blockedBy = BlockReason::NONE;
        blockedThroughEpoch = 0;
        return RecordResult::ACCEPTED;
    }

    bool ObservationRecorder::followCurrentEpoch(std::uint64_t argCurrentEpoch, const std::optional<ConfirmedLoadOrigin>& argCurrent) {
        // An unknown or older epoch is a late call and changes nothing. A newer one drops all work and
        // raises the floor, but adopts nothing: only a capture admitted through admitOrigin() does that,
        // and the served load and its sequence stay as evidence until then.
        if (argCurrentEpoch == 0 || argCurrentEpoch < newestEpoch) {
            return false;
        }
        if (argCurrentEpoch > newestEpoch) {
            discardWork(true);
            newestEpoch = argCurrentEpoch;
            return false;
        }
        if (!servedOrigin || servedOrigin->localEpoch != argCurrentEpoch) {
            return false;
        }
        if (!argCurrent) {
            discardWork(false);
            return false;
        }
        if (*argCurrent != *servedOrigin) {
            if (blockedBy == BlockReason::NONE) {
                block(BlockReason::CONTRADICTORY_ORIGIN, argCurrentEpoch);
                addSaturating(totals.contradictoryOrigin, 1);
            }
            return false;
        }
        return blockedBy == BlockReason::NONE;
    }

    bool ObservationRecorder::normalizeSlot(ParticipantSlot& argSlot) {
        // The rid, base rid and plugin say who the actor is, so they are refused when malformed or too
        // long; only the display name may be cut, and the cut is marked.
        if (!isRid(argSlot.rid) || (!argSlot.baseRid.empty() && !isRid(argSlot.baseRid)) || argSlot.plugin.size() > MAX_PLUGIN_NAME_BYTES) {
            return false;
        }
        // A captured reference carries exactly the fields of its state, so no half-filled one is kept.
        const auto& reference = argSlot.reference;
        const bool  noOperation = reference.registrationOperationId.empty();
        const bool  noBinding = reference.bindingId.empty() && reference.assignmentId.empty() && reference.assignmentRevision == 0 &&
                               reference.characterId == 0;
        const bool  noReason = reference.unresolvedReason.empty();
        bool        consistent = false;
        switch (reference.state) {
            case ReferenceState::UNRESOLVED:
                consistent = noOperation && noBinding &&
                             (reference.unresolvedReason == "not_registered" || reference.unresolvedReason == "registration_terminal" ||
                                 reference.unresolvedReason == "registration_deferred" || reference.unresolvedReason == "predecessor_unsettled" ||
                                 reference.unresolvedReason == "other_load");
                break;
            case ReferenceState::PENDING_REGISTRATION:
                consistent = reference.registrationOperationId.size() == 36 && noBinding && noReason;
                break;
            case ReferenceState::BOUND:
                consistent = noOperation && noReason && reference.bindingId.size() == 36 && reference.assignmentId.size() == 36 &&
                             reference.assignmentRevision >= 1 && reference.characterId > 0;
                break;
            case ReferenceState::PLAYER_ENDPOINT:
                consistent = noOperation && noBinding && noReason;
                break;
        }
        if (!consistent) {
            return false;
        }
        if (argSlot.name.size() > MAX_NAME_BYTES) {
            argSlot.name = Text::limit(std::move(argSlot.name), MAX_NAME_BYTES);
            argSlot.nameTruncated = true;
            addSaturating(totals.truncatedNames, 1);
        }
        return true;
    }

    bool ObservationRecorder::normalizeItem(ItemIdentity& argItem) {
        // Same rule as normalizeSlot: identity is refused when malformed, the name is cut and marked.
        if (!isRid(argItem.baseRid) || argItem.plugin.size() > MAX_PLUGIN_NAME_BYTES) {
            return false;
        }
        if (argItem.name.size() > MAX_NAME_BYTES) {
            argItem.name = Text::limit(std::move(argItem.name), MAX_NAME_BYTES);
            argItem.nameTruncated = true;
            addSaturating(totals.truncatedNames, 1);
        }
        return true;
    }

    void ObservationRecorder::closeWindow() {
        // The facts move into the batch unchanged and in order; the gap since the last batch goes with it.
        ObservationBatch batch;
        batch.operationId = Uuid::random();
        batch.origin = *servedOrigin;
        batch.kind = ObservationKind::TRANSFER;
        batch.transfers = std::move(window->facts);
        batch.firstSeq = batch.transfers.front().captureSeq;
        batch.lastSeq = batch.transfers.back().captureSeq;
        batch.gapBefore = std::exchange(pendingGap, ObservationGap{});
        closedBatches.push_back(std::move(batch));
        window.reset();
    }

    void ObservationRecorder::discardWork(bool argNewEpoch) {
        // Unsent facts are counted before they go. The batch out belongs to its load: within the same
        // load it stays until its outcome, after a new epoch its answer can no longer match anything.
        std::uint64_t facts = window ? window->facts.size() : 0;
        for (const auto& batch : closedBatches) {
            facts += batch.kind == ObservationKind::EQUIP ? 1 : batch.transfers.size();
        }
        window.reset();
        closedBatches.clear();
        if (argNewEpoch) {
            addSaturating(totals.discardedByNewEpoch, facts);
            batchOutId.reset();
            pendingGap = ObservationGap{};
        } else {
            addSaturating(totals.discardedUnsent, facts);
            addSaturating(pendingGap.discardedUnsent, facts);
        }
    }

    void ObservationRecorder::block(BlockReason argReason, std::uint64_t argThroughEpoch) {
        // Unsent work of a blocked load is dropped; the served origin and sequence stay as evidence.
        discardWork(false);
        blockedBy = argReason;
        blockedThroughEpoch = argThroughEpoch;
    }
}
