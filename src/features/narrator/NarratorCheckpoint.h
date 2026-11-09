// The applied narrator checkpoint is copied into each save on the game thread.
#pragma once

#include "core/LoadEpoch.h"
#include "core/Uuid.h"
#include "skyrim/ActorCondition.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace chim {
    class NarratorCheckpoint {
    public:
        static constexpr std::uint32_t RECORD_TYPE = 'NRTR';
        static constexpr std::uint32_t RECORD_VERSION = 1;
        enum class State { Missing, Applied, Invalid };

        static void enableSerialization() { serializationAvailable = true; }
        static State state() { return serializationAvailable ? recordState : State::Invalid; }

        // Only the current game-thread caller may read this view. Copy it before queuing work.
        static std::string_view token() {
            return state() == State::Applied ? std::string_view(applied.data(), applied.size()) : std::string_view{};
        }

        // The caller must first validate the request and narrator selection generation.
        static bool apply(const LoadSession& argSession, std::string_view argParent, std::string_view argChild) {
            if (!ActorCondition::onMainThread() || state() == State::Invalid ||
                LoadEpoch::sessionOf(argSession.localEpoch) != argSession ||
                token() != argParent || argChild == argParent || !Uuid::isValid(argChild)) {
                return false;
            }
            std::ranges::copy(argChild, applied.begin());
            recordState = State::Applied;
            return true;
        }

        static void reset() {
            applied.fill(0);
            recordState = State::Missing;
        }

        // Keep an invalid record invalid across saves, including after an unsupported version.
        static void write(SKSE::SerializationInterface& argInterface) {
            if (recordState == State::Missing) {
                return;
            }
            if (!argInterface.OpenRecord(RECORD_TYPE, RECORD_VERSION) ||
                !argInterface.WriteRecordData(applied.data(), static_cast<std::uint32_t>(applied.size()))) {
                spdlog::error("narrator_checkpoint_write_failed");
            }
        }

        // Duplicates, unsupported versions and malformed tokens fail closed for narrator operations.
        static void read(SKSE::SerializationInterface& argInterface, std::uint32_t argVersion, std::uint32_t argLength) {
            if (recordState == State::Missing && argVersion == RECORD_VERSION && argLength == applied.size() &&
                argInterface.ReadRecordData(applied.data(), static_cast<std::uint32_t>(applied.size())) == applied.size() &&
                Uuid::isValid(std::string_view(applied.data(), applied.size()))) {
                recordState = State::Applied;
                return;
            }
            applied.fill(0);
            recordState = State::Invalid;
            spdlog::warn("narrator_checkpoint_record_invalid version={} length={}", argVersion, argLength);
        }

    private:
        static inline std::array<char, 36> applied{};
        static inline State recordState = State::Missing;
        static inline bool serializationAvailable = false;
    };
}
