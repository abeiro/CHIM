// Validates tagged display separately from the unchanged dialogue projection and delivery lifecycle.
#include "features/chat/NarrationDisplay.h"
#include "chat.h"
#include "json_http.h"

#include <algorithm>

namespace chim {
    // All text is checked before it reaches a game-thread presentation or a page snapshot.
    std::optional<std::vector<DisplaySegment>> readNarrationDisplay(std::string_view argJson, const std::string& argDialogue) {
        if (argJson.size() > 8192) {
            return std::nullopt;
        }
        const auto values = nlohmann::json::parse(argJson, nullptr, false);
        if (!values.is_array() || values.empty() || values.size() > 8) {
            return std::nullopt;
        }
        std::vector<DisplaySegment> segments;
        std::string dialogue;
        std::size_t characters = 0;
        for (const auto& value : values) {
            if (!value.is_object() || value.size() != 2 || !value.contains("kind") || !value["kind"].is_string()
                || !value.contains("text") || !value["text"].is_string()) {
                return std::nullopt;
            }
            const auto kind = value["kind"].get<std::string>();
            const auto text = value["text"].get<std::string>();
            if ((kind != "dialogue" && kind != "narration") || !validChatText(text)) {
                return std::nullopt;
            }
            characters += std::count_if(text.begin(), text.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; })
                + (segments.empty() ? 0 : 1);
            if (characters > 400) {
                return std::nullopt;
            }
            if (kind == "dialogue") {
                if (!dialogue.empty()) {
                    dialogue += ' ';
                }
                dialogue += text;
            }
            segments.push_back({ kind, text });
        }
        return !dialogue.empty() && dialogue == argDialogue ? std::make_optional(std::move(segments)) : std::nullopt;
    }

    // This output only feeds display snapshots, never model history or speech input.
    std::string narrationDisplayJson(const std::vector<DisplaySegment>& argSegments) {
        nlohmann::json values = nlohmann::json::array();
        for (const auto& segment : argSegments) {
            values.push_back({ { "kind", segment.kind }, { "text", segment.text } });
        }
        return dumpJson(values);
    }
}
