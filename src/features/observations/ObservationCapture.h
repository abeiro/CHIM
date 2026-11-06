// Game-thread entry of the observations feature: turns the plain values of one container change or
// equip event into a transfer or equip fact of the confirmed load and hands it to the recorder. It
// installs no event sink, thread or timer; a later integration calls it from a game-thread task with
// values copied out of the event. Every fact stays private to the player and unqualified.

#pragma once

#include "features/observations/ObservationRecorder.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace chim {
    // Reads the game for the observations recorder. Every method runs on the game's main thread only,
    // so the shared recorder and the counters need no lock, and no game pointer outlives a call.
    class ObservationCapture {
    public:
        // A container change copied from TESContainerChangedEvent. argOriginEpoch is LoadEpoch::ready() read
        // when the event arrived, never current() and never a value read again when the task runs; 0 means
        // the load was not ready, and such a capture is skipped. Kept only when exactly one holder is the
        // player, the other is an actor the registry lists as MANAGED, the item exists and argCount is positive.
        static void onContainerChanged(std::uint64_t argOriginEpoch, RE::FormID argOldHolder, RE::FormID argNewHolder, RE::FormID argBaseObject,
            std::int32_t argCount, std::uint16_t argUniqueId);

        // An equip change copied from TESEquipEvent. argOriginEpoch is LoadEpoch::ready() read when the event
        // arrived, as for onContainerChanged(); 0 means not ready and the capture is skipped. Kept only for
        // the player and a weapon or an ordinary spell (not a power, shout or scroll), and never while a
        // load screen shows.
        static void onEquip(std::uint64_t argOriginEpoch, RE::FormID argActor, RE::FormID argBaseObject, std::uint16_t argUniqueId, bool argEquipped);

        // Closes the transfer window once it is a second old. Needs a regular game-thread call to group
        // on time; this slice installs none, so nothing promises when a window closes.
        static void flushDue(ObservationRecorder::Clock::time_point argNow);

        // Game thread only. The next number of the shared sequence for an inventory read of argOrigin's load,
        // taken from the one recorder; call immediately before the read. argOrigin must still be exactly the
        // confirmed origin of its epoch, otherwise STALE_ORIGIN is returned and the recorder is not touched.
        // A blocked load answers SEQUENCE_EXHAUSTED or CONTRADICTORY_ORIGIN by why it is blocked, never BLOCKED.
        static ObservationRecorder::SequenceAllocation allocateSnapshotSequence(const ConfirmedLoadOrigin& argOrigin);

    private:
        // Why a capture was not recorded. Counted per reason and logged only at counts 1, 2, 4, 8, ...
        enum class SkipReason : std::size_t {
            STALE_EPOCH,
            ORIGIN_UNAVAILABLE,
            LOADING_SCREEN,
            NO_PLAYER,
            NO_PLAYER_ENDPOINT,
            UNKNOWN_HOLDER,
            NOT_MANAGED,
            INVALID_COUNT,
            UNKNOWN_ITEM,
            NOT_PLAYER_EQUIP,
            UNSUPPORTED_ITEM,
            RECORDER_REFUSED,
            COUNT,
        };

        // The confirmed origin of argOriginEpoch while that epoch is still the current one. A stale epoch
        // is refused before the recorder is touched; a current epoch without origin drops unsent facts.
        static std::optional<ConfirmedLoadOrigin> currentOrigin(std::uint64_t argOriginEpoch);

        // Copies an actor's rid, plugin provenance, base rid and name. Call with a live actor only.
        static ParticipantSlot readParticipant(const RE::Actor& argActor);

        // Copies a base record's provenance and name; nothing when the form does not exist.
        static std::optional<ItemIdentity> readItem(const RE::TESForm* argForm, std::uint16_t argUniqueId);

        // Counts a skip and logs it at power-of-two counts, so a flood of events writes few lines.
        // argDetail names the recorder result for RECORDER_REFUSED and is empty otherwise.
        static void noteSkip(SkipReason argReason, const char* argDetail = "");

        // The only recorder. Later inventory-read and batch take/finish wrappers forward to it; never make another.
        static inline ObservationRecorder recorder;
        static inline std::array<std::uint64_t, static_cast<std::size_t>(SkipReason::COUNT)> skipCounts{};
    };
}
