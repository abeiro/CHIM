// Local energy thresholds and bounded PCM retention for the single automatic capture owner.
#include "features/voiceinput/AutomaticSegment.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace chim {
    // These are initial engineering caps, not measured speech-detection guarantees.
    bool AutomaticCapturePolicy::valid() const noexcept {
        return std::isfinite(threshold) && threshold >= 0.01 && threshold <= 0.25
            && endDelayMs >= 500 && endDelayMs <= 2000 && arm != 0;
    }

    // Allocate at most one ten-second segment, never the whole silent listening window.
    AutomaticSegment::AutomaticSegment(const AutomaticCapturePolicy& argPolicy) : policy(argPolicy) {
        if (!policy.valid()) { current = State::INVALID; return; }
        pcm.reserve(MAX_PCM);
    }

    // At most one device buffer is accepted per call; odd or invalid sample storage fails closed.
    AutomaticSegment::State AutomaticSegment::push(const std::uint8_t* bytes, std::size_t size) {
        if (current == State::COMPLETE || current == State::LIMIT || current == State::INVALID) { return current; }
        if (!bytes || size == 0 || size > FRAME_BYTES || size % 2 != 0) { current = State::INVALID; pcm.clear(); return current; }
        while (size != 0) {
            const auto amount = (std::min)(size, FRAME_BYTES - partialBytes);
            std::memcpy(partial.data() + partialBytes, bytes, amount);
            partialBytes += amount;
            bytes += amount;
            size -= amount;
            if (partialBytes == FRAME_BYTES) {
                frame();
                partialBytes = 0;
                if (current == State::COMPLETE || current == State::LIMIT) { break; }
            }
        }
        return current;
    }

    // Signed little-endian samples are widened before squaring, including the most negative PCM16 value.
    // Completion is quantized conservatively to100ms frames, never earlier than the configured end delay.
    void AutomaticSegment::frame() {
        std::uint64_t energy = 0;
        for (std::size_t i = 0; i < partial.size(); i += 2) {
            std::int64_t sample = static_cast<unsigned>(partial[i]) | (static_cast<unsigned>(partial[i + 1]) << 8);
            if (sample >= 32768) { sample -= 65536; }
            energy += static_cast<std::uint64_t>(sample * sample);
        }
        const double rms = std::sqrt(static_cast<double>(energy) / 1600.0) / 32768.0;
        const bool above = rms >= policy.threshold;
        if (current == State::LISTENING) {
            if (lookbackBytes == lookback.size()) {
                std::memmove(lookback.data(), lookback.data() + FRAME_BYTES, FRAME_BYTES);
                lookbackBytes -= FRAME_BYTES;
            }
            std::memcpy(lookback.data() + lookbackBytes, partial.data(), FRAME_BYTES);
            lookbackBytes += FRAME_BYTES;
            aboveFrames = above ? aboveFrames + 1 : 0;
            if (aboveFrames >= 2) {
                pcm.assign(lookback.begin(), lookback.begin() + lookbackBytes);
                voicedMs = 200;
                quietMs = 0;
                current = State::RECORDING;
            }
            return;
        }
        if (pcm.size() + FRAME_BYTES >= MAX_PCM) { pcm.clear(); current = State::LIMIT; return; }
        pcm.insert(pcm.end(), partial.begin(), partial.end());
        if (above) { voicedMs += 100; }
        quietMs = rms < policy.threshold / 2 ? quietMs + 100 : 0;
        if (quietMs < policy.endDelayMs) { return; }
        if (voicedMs >= 500) { current = State::COMPLETE; return; }
        // A short burst is discarded locally and must trigger afresh within the same finite listen window.
        pcm.clear();
        lookbackBytes = 0;
        aboveFrames = 0;
        voicedMs = 0;
        quietMs = 0;
        current = State::LISTENING;
    }

    // Taking twice cannot duplicate an upload's PCM.
    std::vector<std::uint8_t> AutomaticSegment::take() {
        if (current != State::COMPLETE) { return {}; }
        current = State::INVALID;
        return std::move(pcm);
    }
}
