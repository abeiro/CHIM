// Bounded display-only tagged text shared by reply and history readers; never a speech or source receipt.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace chim {
    struct DisplaySegment {
        std::string kind;
        std::string text;
    };

    // Reads exact tagged JSON and requires its dialogue projection to equal the existing reply text.
    std::optional<std::vector<DisplaySegment>> readNarrationDisplay(std::string_view argJson, const std::string& argDialogue);

    // Serializes already checked native data for the embedded page.
    std::string narrationDisplayJson(const std::vector<DisplaySegment>& argSegments);

    // Validated turn-local role wire state. It grants no presentation, playback or receipt authority.
    struct ProgressiveNarrationView {
        std::string identity;
        std::string format;
        std::vector<std::string> audio;
        std::vector<std::string> receipts;
        std::vector<DisplaySegment> segments;
        std::size_t audioRoleCount = 0;
        bool complete = false;
        bool needsPresentation = false;
    };

    // Rechecks a growing paired wire list against the previous accepted prefix, then its authoritative final manifest.
    // The caller still owns native fences, lifetime and dispatch; the old full-reply validator remains strict.
    std::optional<ProgressiveNarrationView> readProgressiveNarration(std::string_view argJson,
        const ProgressiveNarrationView* argPrevious = nullptr);
}
