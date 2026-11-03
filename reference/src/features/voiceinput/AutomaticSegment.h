// Bounded local PCM energy segmentation; it never opens a device, calls a recognizer or identifies speech.
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace chim {
    struct AutomaticCapturePolicy {
        double threshold = 0;
        std::uint32_t endDelayMs = 0;
        std::uint64_t arm = 0;
        std::chrono::steady_clock::time_point deadline;
        // Unset/invalid tuning cannot silently enable automatic recording.
        bool valid() const noexcept;
    };

    class AutomaticSegment final {
    public:
        enum class State { LISTENING, RECORDING, COMPLETE, LIMIT, INVALID };
        static constexpr std::size_t FRAME_BYTES = 3200;
        static constexpr std::size_t MAX_PCM = 320000;
        // Keeps only two lookback frames before a trigger and a fixed maximum after it.
        explicit AutomaticSegment(const AutomaticCapturePolicy& argPolicy);
        // Accepts bounded whole PCM samples, including a partial frame; terminal results never change.
        State push(const std::uint8_t* argBytes, std::size_t argSize);
        // Useful to the device adapter for truthful listening/recording state changes.
        State state() const noexcept { return current; }
        // Only a completed segment may leave this owner for transcription.
        std::vector<std::uint8_t> take();

    private:
        // One100ms frame drives trigger, hysteresis, short-burst discard and bounded completion.
        // Raw energy is not a claim that the samples contain a person's voice.
        void frame();
        const AutomaticCapturePolicy policy;
        State current = State::LISTENING;
        std::array<std::uint8_t, FRAME_BYTES> partial{};
        std::size_t partialBytes = 0;
        std::array<std::uint8_t, 2 * FRAME_BYTES> lookback{};
        std::size_t lookbackBytes = 0;
        std::vector<std::uint8_t> pcm;
        unsigned aboveFrames = 0;
        unsigned voicedMs = 0;
        unsigned quietMs = 0;
    };
}
