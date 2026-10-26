// Ephemeral current-panel Open Mic permission, state tokens and finite resume timing; never persisted or networked.
#pragma once

#include "features/voiceinput/AutomaticSegment.h"

#include <cstdint>
#include <optional>

namespace chim {
    class OpenMicSession final {
    public:
        // Startup configuration permits only a later explicit arm; it never restores a session.
        void configure(bool argEnabled, double argThreshold, std::uint32_t argEndDelay) {
            enabled = argEnabled;
            threshold = argThreshold;
            endDelay = argEndDelay;
        }

        // Missing tuning has no active fallback, even when permission was explicitly enabled.
        bool configured() const noexcept { return enabled && AutomaticCapturePolicy{threshold, endDelay, 1, {}}.valid(); }
        // Startup permission is separate from a runtime arm.
        bool permitted() const noexcept { return enabled; }
        // Only an explicit current session can own an arm.
        bool armed() const noexcept { return isArmed; }
        // Mute suppresses AUTO without changing PTT.
        bool muted() const noexcept { return isMuted; }
        // Commands must quote this current non-wrapping token.
        std::uint64_t generation() const noexcept { return token; }
        // All segments share one finite per-arm upload budget.
        std::uint64_t armId() const noexcept { return arm; }
        // Expose only validated local startup tuning.
        double sensitivity() const noexcept { return threshold; }
        // Expose only the local silence delay.
        std::uint32_t endDelayMs() const noexcept { return endDelay; }

        // Token changes reject queued/replayed Arm intents after mute, disarm or an earlier successful arm.
        // Native target/focus/readiness checks remain the caller's responsibility.
        bool begin(std::uint64_t expected, std::chrono::steady_clock::time_point now) {
            if (!configured() || isArmed || expected != token || !advance()) { return false; }
            arm = token;
            deadline = now + std::chrono::seconds(120);
            isArmed = true;
            isMuted = false;
            resumeAfter = now;
            quiet.reset();
            return true;
        }

        // AUTO mute never changes a manual capture or grants another arm's budget.
        bool toggleMute(std::uint64_t expected) {
            if (!isArmed || expected != token || !advance()) { return false; }
            isMuted = !isMuted;
            quiet.reset();
            return true;
        }

        // Every invalidation closes the old state token, including while already off.
        void disarm() noexcept {
            advance();
            isArmed = false;
            isMuted = true;
            quiet.reset();
        }

        // A clock reversal cannot make an expired or not-yet-started arm eligible.
        bool expired(std::chrono::steady_clock::time_point now) const noexcept { return now >= deadline || now < deadline - std::chrono::seconds(120); }

        // One immutable policy follows every segment of the same explicit arm.
        AutomaticCapturePolicy policy() const { return {threshold, endDelay, arm, deadline}; }

        // Manual ownership or any busy/output state must break the quiet guard.
        void pause() noexcept { quiet.reset(); }

        // A successful/unknown upload gets no automatic immediate follow-up attempt.
        void cooldown(std::chrono::steady_clock::time_point now) { resumeAfter = now + std::chrono::seconds(5); quiet.reset(); }

        // Output revisions distinguish a real stable gap from an older sound that ended again.
        bool canListen(std::chrono::steady_clock::time_point now, std::uint64_t revision) {
            if (!isArmed || isMuted || expired(now)) { return false; }
            if (!quiet || *quiet != revision) { quiet = revision; quietSince = now; return false; }
            return now >= quietSince + std::chrono::milliseconds(500) && now >= resumeAfter;
        }

    private:
        // Tokens match JavaScript's safe-integer bound and never wrap into an old UI command.
        bool advance() noexcept {
            if (token >= MAX_STATE_TOKEN) { isArmed = false; isMuted = true; return false; }
            ++token;
            return true;
        }
        static constexpr std::uint64_t MAX_STATE_TOKEN = 9007199254740991ULL;
        bool enabled = false;
        double threshold = 0;
        std::uint32_t endDelay = 0;
        bool isArmed = false;
        bool isMuted = true;
        std::uint64_t token = 1;
        std::uint64_t arm = 0;
        std::chrono::steady_clock::time_point deadline;
        std::chrono::steady_clock::time_point resumeAfter;
        std::optional<std::uint64_t> quiet;
        std::chrono::steady_clock::time_point quietSince;
    };
}
