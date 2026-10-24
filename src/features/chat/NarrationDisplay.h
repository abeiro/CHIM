// Bounded display-only tagged text shared by reply and history readers; never a speech or source receipt.
#pragma once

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
}
