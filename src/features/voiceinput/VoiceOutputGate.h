// Prevents automatic capture while native output is retained by a queue, task, handle or progressive sequence.
#pragma once

#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

namespace chim {
    // Shared lifetime lets an outstanding engine task outlive the voice worker safely.
    struct VoiceOutputState {
        std::atomic<std::uint32_t> holds{0};
        std::atomic<std::uint64_t> revision{1};
        std::atomic<bool> uncertain{false};
    };

    class VoiceOutputGate;

    class VoiceOutputHold final {
    public:
        // The last owner releases its reservation; finishing a ticket alone never releases it.
        ~VoiceOutputHold() { if (owned) { state->holds.fetch_sub(1); } }
        VoiceOutputHold(const VoiceOutputHold&) = delete;
        VoiceOutputHold& operator=(const VoiceOutputHold&) = delete;

        // A failed stop acknowledgement keeps AUTO unavailable until this process exits.
        void markUncertain() noexcept { state->uncertain = true; advance(); }

    private:
        friend class VoiceOutputGate;
        // Reserve before a ticket can escape to another thread; saturation fails closed for capture only.
        // It never prevents speech dispatch or changes its delivery result.
        explicit VoiceOutputHold(std::shared_ptr<VoiceOutputState> argState) : state(std::move(argState)) {
            auto count = state->holds.load();
            while (count < MAX_OUTPUT_HOLDS) {
                if (state->holds.compare_exchange_weak(count, count + 1)) {
                    owned = true;
                    advance();
                    return;
                }
            }
            markUncertain();
        }

        // Monotonic invalidation never wraps into an older capture's generation.
        void advance() noexcept {
            auto value = state->revision.load();
            while (value != (std::numeric_limits<std::uint64_t>::max)()) {
                if (state->revision.compare_exchange_weak(value, value + 1)) { return; }
            }
            state->uncertain = true;
        }

        static constexpr std::uint32_t MAX_OUTPUT_HOLDS = 128;
        std::shared_ptr<VoiceOutputState> state;
        bool owned = false;
    };

    class VoiceOutputGate final {
    public:
        // One state is shared by all native output paths and their retained tickets.
        VoiceOutputGate() : state(std::make_shared<VoiceOutputState>()) {}

        // A ticket or sequence keeps this hold until its final task/handle reference is gone.
        std::shared_ptr<VoiceOutputHold> acquire() { return std::shared_ptr<VoiceOutputHold>(new VoiceOutputHold(state)); }

        // A stable empty snapshot authorizes only this revision, never a later output admission.
        std::optional<std::uint64_t> quietRevision() const noexcept {
            const auto revision = state->revision.load();
            if (state->uncertain.load() || state->holds.load() != 0 || state->revision.load() != revision) { return std::nullopt; }
            return revision;
        }

        // Rechecked at capture/upload/publication boundaries, including after output ended again.
        bool stillQuiet(std::uint64_t argRevision) const noexcept {
            const auto quiet = quietRevision();
            return quiet && *quiet == argRevision;
        }

        // Unknown cleanup cannot be repaired by an arm command or a timer.
        bool reliable() const noexcept { return !state->uncertain.load(); }

    private:
        std::shared_ptr<VoiceOutputState> state;
    };
}
