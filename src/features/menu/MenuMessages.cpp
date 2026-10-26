// Parses the master menu page's commands and writes its snapshots (see MenuMessages.h).

#include "features/menu/MenuMessages.h"

#include "json_http.h"

namespace chim {
    // Accepts action/session, plus an allowlisted preference only for explicit activation saves.
    // Identity, revision and context remain native-owned; every other shape is INVALID.
    MenuCommand MenuMessages::parseCommand(std::string_view argJson) {
        MenuCommand command;
        if (argJson.empty() || argJson.size() > MAX_CUSTOM_COMMAND_BYTES) {
            return command;
        }
        const auto doc = parseBoundedJson(std::string(argJson));
        if (!doc.is_object() || (doc.size() != 2 && doc.size() != 3 && doc.size() != 4)) {
            return command;
        }
        const auto action = doc.find("action");
        const auto session = doc.find("session");
        if (action == doc.end() || session == doc.end() || !action->is_string()) {
            return command;
        }

        // Only a positive integer within the JavaScript-safe range is a session.
        std::uint64_t token = 0;
        if (session->is_number_unsigned()) {
            token = session->get<std::uint64_t>();
        } else if (session->is_number_integer() && session->get<std::int64_t>() > 0) {
            token = static_cast<std::uint64_t>(session->get<std::int64_t>());
        }
        if (token == 0 || token > MAX_TOKEN) {
            return command;
        }

        const auto& name = action->get_ref<const std::string&>();
        if (name == "npc_custom_save") {
            if (doc.size() != 4 || !doc.contains("custom") || !doc["custom"].is_string()
                || !doc.contains("detailsRequest") || !doc["detailsRequest"].is_number_unsigned()) { return command; }
            const auto request = doc["detailsRequest"].get<std::uint64_t>();
            const auto& text = doc["custom"].get_ref<const std::string&>();
            if (request == 0 || request > MAX_TOKEN || !NpcDetailsMessages::validCustomText(text)) { return command; }
            command.action = MenuAction::NPC_CUSTOM_SAVE;
            command.session = token;
            command.detailsRequest = request;
            command.custom = text;
            return command;
        }
        if (argJson.size() > MAX_COMMAND_BYTES) { return command; }
        if (name == "settings_back") {
            if (doc.size() != 3 || !doc.contains("settingsRequest") || !doc["settingsRequest"].is_number_unsigned()) { return command; }
            const auto request = doc["settingsRequest"].get<std::uint64_t>();
            if (request > MAX_TOKEN) { return command; }
            command.action = MenuAction::SETTINGS_BACK;
            command.session = token;
            command.settingsRequest = request;
            return command;
        }
        if (name == "narration_save") {
            if (doc.size() != 4 || !doc.contains("mode") || !doc["mode"].is_string() ||
                !doc.contains("settingsRequest") || !doc["settingsRequest"].is_number_unsigned()) { return command; }
            const auto request = doc["settingsRequest"].get<std::uint64_t>();
            const auto& mode = doc["mode"].get_ref<const std::string&>();
            if (request == 0 || request > MAX_TOKEN || (mode != "off" && mode != "text_only" && mode != "character_voice")) { return command; }
            command.action = MenuAction::NARRATION_SAVE;
            command.session = token;
            command.settingsRequest = request;
            command.narrationMode = mode;
            return command;
        }
        if (name == "learned_newest" || name == "learned_older" || name == "learned_refresh" || name == "learned_back") {
            if (doc.size() != 3 || !doc.contains("detailsRequest") || !doc["detailsRequest"].is_number_unsigned()) { return command; }
            const auto request = doc["detailsRequest"].get<std::uint64_t>();
            if (request == 0 || request > MAX_TOKEN) { return command; }
            if (name == "learned_newest") { command.action = MenuAction::LEARNED_NEWEST; }
            else if (name == "learned_older") { command.action = MenuAction::LEARNED_OLDER; }
            else if (name == "learned_refresh") { command.action = MenuAction::LEARNED_REFRESH; }
            else { command.action = MenuAction::LEARNED_BACK; }
            command.session = token;command.detailsRequest = request;return command;
        }
        if (name == "npc_activation_set") {
            const auto preference = doc.find("preference");
            if (doc.size() != 3 || preference == doc.end() || !preference->is_string()) {
                return command;
            }
            const auto& value = preference->get_ref<const std::string&>();
            if (value != "automatic" && value != "always_enabled" && value != "excluded") {
                return command;
            }
            command.action = MenuAction::NPC_ACTIVATION_SET;
            command.preference = value;
            command.session = token;
            return command;
        }
        if (doc.size() != 2) {
            return command;
        }
        if (name == "open_chat") {
            command.action = MenuAction::OPEN_CHAT;
        } else if (name == "open_narrators") {
            command.action = MenuAction::OPEN_NARRATORS;
        } else if (name == "open_browser") {
            command.action = MenuAction::OPEN_BROWSER;
        } else if (name == "close") {
            command.action = MenuAction::CLOSE;
        } else if (name == "npc_details") {
            command.action = MenuAction::NPC_DETAILS;
        } else if (name == "npc_activation_refresh") {
            command.action = MenuAction::NPC_ACTIVATION_REFRESH;

        } else if (name == "settings") {
            command.action = MenuAction::SETTINGS;
        } else if (name == "diary_back") {
            command.action = MenuAction::DIARY_BACK;
        } else if (name == "diary_newest") {
            command.action = MenuAction::DIARY_NEWEST;
        } else if (name == "diary_older") {
            command.action = MenuAction::DIARY_OLDER;
        } else if (name == "diary_refresh") {
            command.action = MenuAction::DIARY_REFRESH;
        } else if (name == "history_newest") {
            command.action = MenuAction::HISTORY_NEWEST;
        } else if (name == "history_older") {
            command.action = MenuAction::HISTORY_OLDER;
        } else if (name == "history_retry") {
            command.action = MenuAction::HISTORY_RETRY;
        } else if (name == "status_bar") {
            command.action = MenuAction::STATUS_BAR;
        } else if (name == "minihud") {
            command.action = MenuAction::MINIHUD;
        } else if (name == "minihud_refresh") {
            command.action = MenuAction::MINIHUD_REFRESH;
        } else {
            return command;
        }
        command.session = token;
        return command;
    }

    // The caller bounds the text fields; dumpJson keeps invalid UTF-8 from throwing.
    // Recent lines carry only their role, speaker and text; npc is written by npcPageJson
    // settings by settingsPageJson and history by historyPageJson. recentDeferred is added only
    // when set, so every other snapshot keeps exactly its earlier members and bytes.
    std::string MenuMessages::renderJson(const MenuView& argView) {
        nlohmann::json recent = nlohmann::json::array();
        for (const auto& line : argView.recent) {
            recent.push_back({
                { "role", line.npc ? "npc" : "player" },
                { "speaker", line.speaker },
                { "text", line.text },
            });
            if (!line.segments.empty()) {
                recent.back()["segments"] = nlohmann::json::parse(narrationDisplayJson(line.segments));
            }
        }
        // Only fixed reason/source labels and validated codes cross into this local view.
        const auto bindingJson = [](const ControlBinding& binding) {
            const auto reason = binding.reason == ControlBinding::Reason::UNBOUND ? "unbound"
                : binding.reason == ControlBinding::Reason::INVALID ? "invalid"
                : binding.reason == ControlBinding::Reason::COLLISION ? "collision" : "bound";
            return nlohmann::json{{"configured", binding.configured ? nlohmann::json(*binding.configured) : nlohmann::json(nullptr)},
                {"effective", binding.effective}, {"source", binding.fromIni ? "ini" : "default"}, {"reason", reason}};
        };
        nlohmann::json snapshot = {
            { "revision", argView.revision },
            { "session", argView.session },
            { "visible", argView.visible },
            { "version", argView.version },
            { "message", argView.message },
            { "canOpenChat", argView.canOpenChat },
            { "browser", argView.browser },
            { "controls", {{"chat", bindingJson(argView.chatBinding)}, {"menu", bindingJson(argView.menuBinding)}} },
            { "voiceControl", bindingJson(argView.voiceBinding) },
            { "manualActivationControl", bindingJson(argView.manualActivationBinding) },
            { "activationEntry", argView.activationEntry },
            { "recent", recent },
            { "recentTruncated", argView.recentTruncated },
            { "npc", npcPageJson(argView.npc) },
            { "settings", settingsPageJson(argView.settings) },
            { "history", historyPageJson(argView.history) },
            { "diary", diaryPageJson(argView.diary) },
            { "learned", learnedPageJson(argView.learned) },
            { "statusBar", { { "available", argView.statusBarAvailable }, { "enabled", argView.statusBarEnabled } } },
            { "miniHud", { { "available", argView.miniHudAvailable }, { "enabled", argView.miniHudEnabled } } },
        };
        if (argView.recentDeferred) {
            snapshot["recentDeferred"] = true;
        }
        return dumpJson(snapshot);
    }
}
