// Numbers and groups the player's transfer and equip facts of one confirmed load. It owns the one
// capture sequence of a client_load_id (shared with future inventory reads), the one-second transfer
// window, the bounded queue of closed batches and the single batch out at a time. It touches no game
// or network code; the caller runs every method on the game thread, so it needs no lock.
//
// Load rules: the recorder remembers the newest local epoch it has seen (the epoch floor) and the last
// load it served with its sequence, even after that load's work was thrown away. Work from an older
// epoch, a load ID used again in a newer epoch, or a second origin in the same epoch can therefore
// never revive an old load or rewind its sequence. Losing readiness inside one load only drops unsent
// facts; the sequence and the batch already out stay.

#pragma once

#include "features/observations/ObservationFacts.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // Sequencing and batching of observation facts for the load being played.
    class ObservationRecorder {
    public:
        using Clock = std::chrono::steady_clock;

        // Transfers with the same two actors within this time of the window's first fact share a batch.
        static constexpr auto        WINDOW_LENGTH = std::chrono::milliseconds(1000);
        // Safety bounds chosen for this component, not limits taken from the server.
        static constexpr std::size_t MAX_WINDOW_FACTS = 128;
        static constexpr std::size_t MAX_CLOSED_BATCHES = 8;
        // Longest retained text. Names are cut (and marked) at MAX_NAME_BYTES; plugin names and origin
        // IDs are identities, so a longer one is refused rather than cut into another identity.
        static constexpr std::size_t MAX_NAME_BYTES = 256;
        static constexpr std::size_t MAX_PLUGIN_NAME_BYTES = 260;
        static constexpr std::size_t MAX_ORIGIN_ID_BYTES = 64;
        // A rid is always 8 uppercase hexadecimal digits (ReferenceResolver::toRid).
        static constexpr std::size_t RID_LENGTH = 8;

        // Why a fact or sequence request was or was not taken. Every refusal is counted in diagnostics, and
        // a refused transfer or equip with QUEUE_FULL is recorded in the next batch's gap. A refused fact may
        // still have admitted a valid newer load first, discarding older-epoch work. CONTRADICTORY_ORIGIN
        // and SEQUENCE_EXHAUSTED block the load and drop its unsent work.
        enum class RecordResult {
            ACCEPTED,
            MALFORMED_ORIGIN,      // zero epoch or generation, empty or oversized IDs
            STALE_ORIGIN,          // older than the newest epoch seen
            CONTRADICTORY_ORIGIN,  // another origin in the same epoch, or the old load ID in a newer epoch
            BLOCKED,               // the load is blocked until a new client_load_id in a newer epoch
            MALFORMED_FACT,        // bad rid, oversized plugin name, nonpositive count, same actor twice,
                                   // or a captured reference whose fields do not match its state
            QUEUE_FULL,            // the window could not close: MAX_CLOSED_BATCHES batches are waiting
            SEQUENCE_EXHAUSTED,    // the positive signed 64-bit sequence has no next value
        };

        // How the batch that was taken ended. Every outcome is final: nothing is resent or regrouped.
        enum class BatchOutcome {
            ACCEPTED,
            REJECTED,
            UNCERTAIN,
        };

        // Why the current load takes nothing more.
        enum class BlockReason {
            NONE,
            CONTRADICTORY_ORIGIN,
            SEQUENCE_EXHAUSTED,
        };

        // Result of allocateSnapshotSequence(); captureSeq is set only when result is ACCEPTED.
        struct SequenceAllocation {
            RecordResult result = RecordResult::MALFORMED_ORIGIN;
            std::int64_t captureSeq = 0;
        };

        // Totals since the recorder was made, for diagnostics. Each one stops at its maximum.
        struct Counters {
            std::uint64_t acceptedFacts = 0;
            std::uint64_t snapshotSequences = 0;
            std::uint64_t malformedOrigin = 0;
            std::uint64_t staleOrigin = 0;
            std::uint64_t contradictoryOrigin = 0;
            std::uint64_t blocked = 0;
            std::uint64_t malformedFact = 0;
            std::uint64_t queueFull = 0;
            std::uint64_t sequenceExhausted = 0;
            std::uint64_t truncatedNames = 0;
            // Facts accepted and later thrown away unsent: readiness lost, or a newer epoch began.
            std::uint64_t discardedUnsent = 0;
            std::uint64_t discardedByNewEpoch = 0;
            std::uint64_t finishedAccepted = 0;
            std::uint64_t finishedRejected = 0;
            std::uint64_t finishedUncertain = 0;
            // finishBatch() calls naming no batch that is out, such as a late answer of an old load.
            std::uint64_t unknownFinish = 0;
        };

        // Adds one transfer of argOrigin's load, observed at argNow. Joins the open window when the two
        // actors match and the window is under a second old and not full; otherwise closes that window
        // first. Capacity is checked before a sequence number is used.
        RecordResult recordTransfer(const ConfirmedLoadOrigin& argOrigin, TransferFact argFact, Clock::time_point argNow);

        // Adds one player equip change as its own batch, closing any open transfer window first.
        RecordResult recordEquip(const ConfirmedLoadOrigin& argOrigin, EquipFact argFact);

        // For a later inventory read: closes any open transfer window and returns the next number of the
        // same shared sequence. Call immediately before the actual inventory read, not when replying.
        SequenceAllocation allocateSnapshotSequence(const ConfirmedLoadOrigin& argOrigin);

        // The confirmed origin of argExpectedEpoch disappeared while that epoch is still current (readiness
        // lost). Drops unsent facts only; the sequence and the batch out stay. Any other epoch: no change.
        void onOriginUnavailable(std::uint64_t argExpectedEpoch);

        // Closes the open window once it is a full second old. argCurrentEpoch and argCurrent are
        // LoadEpoch::current() and its confirmed origin, read by the caller just before.
        void closeDueWindow(std::uint64_t argCurrentEpoch, const std::optional<ConfirmedLoadOrigin>& argCurrent, Clock::time_point argNow);

        // Hands out the oldest closed batch (closing a due window first) unless one is already out. The
        // batch stays out until finishBatch() names its operation ID.
        std::optional<ObservationBatch> takeNextBatch(std::uint64_t argCurrentEpoch, const std::optional<ConfirmedLoadOrigin>& argCurrent,
            Clock::time_point argNow);

        // Ends the batch that is out when argOperationId is exactly its ID. Returns false and changes
        // nothing else for any other ID, so a late answer can never release a newer batch.
        bool finishBatch(const std::string& argOperationId, BatchOutcome argOutcome);

        // Read-only state for diagnostics and checks.
        const Counters& counters() const { return totals; }
        std::uint64_t   epochFloor() const { return newestEpoch; }
        BlockReason     blockReason() const { return blockedBy; }
        bool            hasBatchOut() const { return batchOutId.has_value(); }
        std::size_t     closedBatchCount() const { return closedBatches.size(); }
        std::size_t     openWindowFacts() const { return window ? window->facts.size() : 0; }

    private:
        // The transfers gathered since the window opened, in capture order.
        struct OpenWindow {
            std::vector<TransferFact> facts;
            Clock::time_point         openedAt;
        };

        // Checks argOrigin against the epoch floor and the load served, adopting a new load (and starting
        // its sequence at 1) only for a new client_load_id in a newer epoch.
        RecordResult admitOrigin(const ConfirmedLoadOrigin& argOrigin);

        // Applies the caller's view of the current epoch for closeDueWindow/takeNextBatch. Returns true
        // when the served load is current, confirmed and not blocked.
        bool followCurrentEpoch(std::uint64_t argCurrentEpoch, const std::optional<ConfirmedLoadOrigin>& argCurrent);

        // Bounds the text of a fact: refuses malformed rids and oversized plugin names, cuts long names.
        bool normalizeSlot(ParticipantSlot& argSlot);
        bool normalizeItem(ItemIdentity& argItem);

        // Turns the open window into a closed batch with its own operation ID.
        void closeWindow();

        // Throws away the open window and closed batches. For a new epoch the batch out and the gap
        // record also go; within the same load they stay.
        void discardWork(bool argNewEpoch);

        // Stops the load until a new client_load_id arrives in an epoch newer than argThroughEpoch.
        void block(BlockReason argReason, std::uint64_t argThroughEpoch);

        std::uint64_t                      newestEpoch = 0;
        // The last load adopted and the last sequence number it used. Kept as evidence after its work is
        // dropped, until a new valid load replaces it.
        std::optional<ConfirmedLoadOrigin> servedOrigin;
        std::int64_t                       lastSeq = 0;
        BlockReason                        blockedBy = BlockReason::NONE;
        std::uint64_t                      blockedThroughEpoch = 0;
        std::optional<OpenWindow>          window;
        std::deque<ObservationBatch>       closedBatches;
        std::optional<std::string>         batchOutId;
        // Facts lost since the last batch closed; given to the next batch of the same load.
        ObservationGap                     pendingGap;
        Counters                           totals;
    };
}
