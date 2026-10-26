// Validates tagged display separately from the unchanged dialogue projection and delivery lifecycle.
#include "features/chat/NarrationDisplay.h"
#include "chat.h"
#include "json_http.h"
#include "voice.h"

#include <algorithm>
#include <cstdint>

namespace chim {
    namespace {
        // Turn fence bounds shared with the paired list reader and the server contract.
        constexpr std::uint64_t MAX_TURN_REVISION = 9007199254740991ULL;
        constexpr std::uint64_t MAX_TURN_LOAD_GENERATION = 4294967295ULL;

        // True for a signed or unsigned JSON integer in [argMin, argMax]; floats, bools and other types fail.
        bool integerInRange(const nlohmann::json& argValue, std::uint64_t argMin, std::uint64_t argMax) {
            if (argValue.is_number_unsigned()) {
                const auto value = argValue.get<std::uint64_t>();
                return value >= argMin && value <= argMax;
            }
            if (argValue.is_number_integer()) {
                const auto value = argValue.get<std::int64_t>();
                return value >= 0 && static_cast<std::uint64_t>(value) >= argMin && static_cast<std::uint64_t>(value) <= argMax;
            }
            return false;
        }

        // Prefixes may contain only asides; complete replies still require dialogue in their existing public reader.
        std::optional<std::vector<DisplaySegment>> readRolePrefix(const nlohmann::json& values) {
            if (!values.is_array() || values.empty() || values.size() > 8) {
                return std::nullopt;
            }
            std::vector<DisplaySegment> segments;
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
                segments.push_back({ kind, text });
            }
            return segments;
        }

        // Text-only speech and the final reply use dialogue; voiced role units use their entire ordered projection.
        std::string roleText(const std::vector<DisplaySegment>& segments, bool dialogueOnly) {
            std::string text;
            for (const auto& segment : segments) {
                if (!dialogueOnly || segment.kind == "dialogue") {
                    if (!text.empty()) { text += ' '; }
                    text += segment.text;
                }
            }
            return text;
        }
    }

    // All text is checked before it reaches a game-thread presentation or a page snapshot.
    std::optional<std::vector<DisplaySegment>> readNarrationDisplay(std::string_view argJson, const std::string& argDialogue) {
        if (argJson.size() > 8192) {
            return std::nullopt;
        }
        auto segments = readRolePrefix(nlohmann::json::parse(argJson, nullptr, false));
        return segments && !argDialogue.empty() && roleText(*segments, true) == argDialogue ? std::move(segments) : std::nullopt;
    }

    // No output is performed here: a coherent native presentation/receipt owner must explicitly consume this result.
    std::optional<ProgressiveNarrationView> readProgressiveNarration(std::string_view argJson, const ProgressiveNarrationView* argPrevious) {
        if (argJson.size() > MAX_TURN_RESPONSE_BYTES || (argPrevious && argPrevious->audio.size() != argPrevious->receipts.size())) { return std::nullopt; }
        const auto list = parseBoundedJson(std::string(argJson));
        const auto stringIs = [](const nlohmann::json& value, const char* key, std::string_view expected) {
            const auto it = value.find(key);
            return it != value.end() && it->is_string() && it->get_ref<const std::string&>() == expected;
        };
        if (!list.is_object() || !list.contains("turn") || !list["turn"].is_object()
            || !list.contains("generation_complete") || !list["generation_complete"].is_boolean()
            || !list.contains("speeches") || !list["speeches"].is_array() || list["speeches"].size() > 8) {
            return std::nullopt;
        }
        const auto& turn = list["turn"];
        ProgressiveNarrationView view;
        view.complete = list["generation_complete"].get<bool>();
        if (!stringIs(turn, "schema", "chim.dialogue_turn/1") || !stringIs(turn, "speech_mode", "segments_v1")
            || !stringIs(turn, "status", view.complete ? "ready" : "generating")) { return std::nullopt; }
        const auto format = turn.find("presentation_format");
        const auto requested = turn.find("requested_presentation_format");
        if (format == turn.end() || !format->is_string() || requested == turn.end() || !requested->is_string()) { return std::nullopt; }
        view.format = format->get<std::string>();
        const auto capability = requested->get<std::string>();
        if ((view.format != "narration_text_v1" && view.format != "narration_voice_v1")
            || (capability != "narration_text_v1" && capability != "narration_voice_v1")
            || (view.format == "narration_voice_v1" && capability != "narration_voice_v1")) { return std::nullopt; }
        nlohmann::json identity = nlohmann::json::object();
        for (const auto* key : { "turn_id", "client_id", "game_instance_id", "target_rid" }) {
            if (!turn.contains(key) || !turn[key].is_string() || turn[key].get_ref<const std::string&>().empty()) { return std::nullopt; }
            identity[key] = turn[key];
        }
        if (!validRequestId(turn["turn_id"].get_ref<const std::string&>())) { return std::nullopt; }
        for (const auto* key : { "context_revision", "turn_revision", "load_generation" }) {
            const bool generation = std::string_view(key) == "load_generation";
            if (!turn.contains(key) || !integerInRange(turn[key], generation ? 0 : 1, generation ? MAX_TURN_LOAD_GENERATION : MAX_TURN_REVISION)) {
                return std::nullopt;
            }
            identity[key] = turn[key];
        }
        const auto target = turn.find("target");
        if (target == turn.end() || !target->is_object() || target->size() != 3
            || !target->contains("plugin") || !(*target)["plugin"].is_string() || (*target)["plugin"].get_ref<const std::string&>().empty()
            || !target->contains("local_form_id") || !(*target)["local_form_id"].is_string()
            || !target->contains("name") || !(*target)["name"].is_string() || (*target)["name"].get_ref<const std::string&>().empty()) { return std::nullopt; }
        const auto hex = [](const std::string& value, std::size_t size) {
            return value.size() == size && std::all_of(value.begin(), value.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
            });
        };
        if (!hex(turn["target_rid"].get<std::string>(), 8) || turn["target_rid"] == "00000000"
            || !hex((*target)["local_form_id"].get<std::string>(), 6)) { return std::nullopt; }
        identity["target"] = *target;
        identity["requested_presentation_format"] = capability;
        view.identity = dumpJson(identity);
        if (!stringIs(turn, "segments_path", "/api/v1/dialogue/turns/" + turn["turn_id"].get<std::string>() + "/speeches")
            || (argPrevious && (view.identity != argPrevious->identity || view.format != argPrevious->format))) { return std::nullopt; }

        std::vector<std::string> ids;
        const bool textOnly = view.format == "narration_text_v1";
        // Audio descriptions are immutable; only a previously null, exactly matching delivery observation may advance.
        for (const auto& line : list["speeches"]) {
            if (!line.is_object() || !stringIs(line, "content", "ordered_segments") || !line.contains("segments")
                || !line.contains("display_start") || !line["display_start"].is_number_integer()
                || line["display_start"] != view.segments.size() || !line.contains("text") || !line["text"].is_string()
                || !line.contains("delivery")) { return std::nullopt; }
            auto group = readRolePrefix(line["segments"]);
            if (!group) { return std::nullopt; }
            const auto dialogueCount = std::count_if(group->begin(), group->end(), [](const DisplaySegment& s) { return s.kind == "dialogue"; });
            if (textOnly || view.segments.empty()) {
                if (dialogueCount != 1 || group->back().kind != "dialogue") { return std::nullopt; }
            } else if (group->size() != 1) { return std::nullopt; }
            if (line["text"] != roleText(*group, textOnly)) { return std::nullopt; }
            auto audio = line;
            if (audio.contains("content_type") && !stringIs(audio, "content_type", "audio/wav")) { return std::nullopt; }
            audio["content_type"] = "audio/wav";
            SpeechMeta meta;
            if (!readSpeechMeta(audio, meta, true) || std::find(ids.begin(), ids.end(), meta.speechId) != ids.end()) { return std::nullopt; }
            ids.push_back(meta.speechId);
            const auto& receipt = line["delivery"];
            if (!receipt.is_null()) {
                if (!receipt.is_object() || !stringIs(receipt, "turn_id", turn["turn_id"].get<std::string>())
                    || !stringIs(receipt, "speech_id", meta.speechId) || !receipt.contains("reason")
                    || !receipt.contains("at") || !receipt["at"].is_string() || receipt["at"].get_ref<const std::string&>().empty()) { return std::nullopt; }
                if (stringIs(receipt, "status", "spoken")) {
                    if (!receipt["reason"].is_null()) { return std::nullopt; }
                } else if (!stringIs(receipt, "status", "not_spoken") || !receipt["reason"].is_string()
                    || !validDeliveryReason(receipt["reason"].get_ref<const std::string&>())) { return std::nullopt; }
            }
            view.receipts.push_back(receipt.is_null() ? std::string() : dumpJson(receipt));
            audio.erase("delivery");
            view.audio.push_back(dumpJson(audio));
            view.segments.insert(view.segments.end(), group->begin(), group->end());
            if (!readRolePrefix(nlohmann::json::parse(narrationDisplayJson(view.segments), nullptr, false))) { return std::nullopt; }
        }
        if (argPrevious) {
            if (view.audio.size() < argPrevious->audio.size() || !std::equal(argPrevious->audio.begin(), argPrevious->audio.end(), view.audio.begin())) { return std::nullopt; }
            for (std::size_t i = 0; i < argPrevious->receipts.size(); ++i) {
                if (!argPrevious->receipts[i].empty() && argPrevious->receipts[i] != view.receipts[i]) { return std::nullopt; }
            }
        }
        view.audioRoleCount = view.segments.size();
        const auto reply = turn.find("reply");
        // Text-only final asides may extend display, while voiced final roles must all have a real audio unit.
        if (view.complete) {
            if (view.audio.empty() || reply == turn.end() || !reply->is_object() || !reply->contains("segments")
                || !reply->contains("text") || !(*reply)["text"].is_string()
                || !reply->contains("speaker_name") || !(*reply)["speaker_name"].is_string()
                || (*reply)["speaker_name"].get_ref<const std::string&>().empty() || (*reply)["speaker_name"].get_ref<const std::string&>().size() > 1024
                || (*reply)["speaker_name"] != (*target)["name"]
                || (reply->contains("speech") && !(*reply)["speech"].is_null())) { return std::nullopt; }
            auto final = readNarrationDisplay(dumpJson((*reply)["segments"]), (*reply)["text"].get<std::string>());
            if (!final || final->size() < view.audioRoleCount) { return std::nullopt; }
            const auto prefixMatches = std::equal(view.segments.begin(), view.segments.end(), final->begin(), [](const DisplaySegment& a, const DisplaySegment& b) {
                return a.kind == b.kind && a.text == b.text;
            });
            if (!prefixMatches || (!textOnly && final->size() != view.audioRoleCount)
                || std::any_of(final->begin() + view.audioRoleCount, final->end(), [](const DisplaySegment& s) { return s.kind != "narration"; })) { return std::nullopt; }
            view.segments = std::move(*final);
        } else if (reply == turn.end() || !reply->is_null()) { return std::nullopt; }
        if (argPrevious && argPrevious->complete && (!view.complete || view.audio.size() != argPrevious->audio.size()
            || narrationDisplayJson(view.segments) != narrationDisplayJson(argPrevious->segments))) { return std::nullopt; }
        view.needsPresentation = textOnly && std::any_of(view.segments.begin(), view.segments.end(), [](const DisplaySegment& s) { return s.kind == "narration"; });
        return view;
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
