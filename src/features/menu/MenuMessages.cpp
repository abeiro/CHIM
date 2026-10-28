// The master menu model (see MenuMessages.h): parses the page's commands, derives page
// cursors from the page answers and writes and fits the snapshots.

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
                {"effective", binding.effective}, {"source", PluginConfig::sourceName(binding.source)}, {"reason", reason}};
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
            { "npc", npcPageJson(argView.pages.npc) },
            { "settings", settingsPageJson(argView.pages.settings) },
            { "history", historyPageJson(argView.pages.history) },
            { "diary", diaryPageJson(argView.pages.diary) },
            { "learned", learnedPageJson(argView.pages.learned) },
            { "statusBar", { { "available", argView.statusBarAvailable }, { "enabled", argView.statusBarEnabled } } },
            { "miniHud", { { "available", argView.miniHudAvailable }, { "enabled", argView.miniHudEnabled } } },
        };
        if (argView.recentDeferred) {
            snapshot["recentDeferred"] = true;
        }
        return dumpJson(snapshot);
    }

    // Requesting one feature clears the others' answers, so at most one of NPC Details, Settings,
    // History and Diary is filled; a ready Learned page also keeps its parent npc.details. That
    // usually keeps the snapshot below MAX_RENDER_BYTES. A valid History page and the hidden
    // Recent can each fit yet overflow together; Recent cannot change while the menu is open, so the page
    // can reuse the copy it accepted earlier in this session, and the marker lets a page without
    // that copy report it missing. Anything still too long drops the answers instead of sending
    // a snapshot the page would refuse.
    MenuRender MenuMessages::fitSnapshot(MenuView& argView, MenuPages& argPages, const RecentSnapshot& argRecent) {
        MenuRender result;
        result.json = renderJson(argView);
        result.fullBytes = result.json.size();
        if (result.json.size() > MAX_RENDER_BYTES && argPages.history.state == NpcDetailsState::READY && argPages.history.page
            && !argView.recent.empty()) {
            argView.recent.clear();
            argView.recentTruncated = false;
            argView.recentDeferred = true;
            result.json = renderJson(argView);
            result.recentDeferred = result.json.size() <= MAX_RENDER_BYTES;
        }
        if (result.json.size() > MAX_RENDER_BYTES) {
            result.oversizedBytes = result.json.size();
            dropOversizedAnswers(argPages);
            // The dropped History answer no longer needs the room, so Recent is sent normally again.
            if (argView.recentDeferred) {
                argView.recent = argRecent.lines;
                argView.recentTruncated = argRecent.truncated;
                argView.recentDeferred = false;
            }
            argView.pages = argPages;
            result.json = renderJson(argView);
            if (result.json.size() > MAX_RENDER_BYTES) {
                result.json.clear();
            }
        }
        return result;
    }

    // Each filled page answer becomes a visible too_large state; the scope link of a dropped
    // NPC Details answer goes with it, so no unknown Custom save is reported against it.
    void MenuMessages::dropOversizedAnswers(MenuPages& argPages) {
        if (argPages.learned.page) {
            argPages.learned.state = NpcDetailsState::UNAVAILABLE;
            argPages.learned.reason = "too_large";
            argPages.learned.page.reset();
        }
        if (argPages.diary.page) {
            argPages.diary.state = NpcDetailsState::UNAVAILABLE;
            argPages.diary.reason = "too_large";
            argPages.diary.page.reset();
        }
        if (argPages.npc.details) {
            argPages.npc.state = NpcDetailsState::UNAVAILABLE;
            argPages.npc.reason = "too_large";
            argPages.npc.details.reset();
            argPages.npc.customScope.clear();
            argPages.npc.customUncertainRevision = 0;
        }
        if (argPages.settings.settings) {
            argPages.settings.state = NpcDetailsState::UNAVAILABLE;
            argPages.settings.reason = "too_large";
            argPages.settings.settings.reset();
        }
        if (argPages.history.page) {
            argPages.history.state = NpcDetailsState::UNAVAILABLE;
            argPages.history.reason = "too_large";
            argPages.history.page.reset();
        }
    }

    // Only the cursor, revision and epoch of a ready page the server sent can be followed;
    // nothing here comes from the page's command except which step it asked for.
    MenuPageCursor MenuMessages::pageCursor(const MenuPages& argPages, MenuAction argAction) {
        MenuPageCursor cursor;
        if (argAction == MenuAction::LEARNED_OLDER) {
            const auto& learned = argPages.learned;
            if (learned.state != NpcDetailsState::READY || !learned.page || !learned.page->hasMore || !learned.page->older
                || !learned.page->revision || !learned.page->epoch) {
                cursor.refused = true;
                return cursor;
            }
            cursor.before = learned.page->older;
            cursor.revision = learned.page->revision;
            cursor.epoch = learned.page->epoch;
            cursor.pageIndex = learned.pageIndex + 1;
        } else if (argAction == MenuAction::DIARY_OLDER) {
            const auto& diary = argPages.diary;
            if (diary.state != NpcDetailsState::READY || !diary.page || !diary.page->hasMore || !diary.page->older || !diary.page->revision) {
                cursor.refused = true;
                return cursor;
            }
            cursor.before = diary.page->older;
            cursor.revision = diary.page->revision;
            cursor.pageIndex = diary.pageIndex + 1;
        } else if (argAction == MenuAction::HISTORY_OLDER) {
            const auto& history = argPages.history;
            if (history.state != NpcDetailsState::READY || !history.page || !history.page->hasMore || !history.page->nextBefore) {
                cursor.refused = true;
                return cursor;
            }
            cursor.historyBefore = history.page->nextBefore;
            cursor.pageIndex = history.pageIndex < 0xFFFFFFFFu ? history.pageIndex + 1 : history.pageIndex;
        } else if (argAction == MenuAction::HISTORY_RETRY && argPages.history.state != NpcDetailsState::IDLE) {
            // The same request would be refused again, so it is not repeated.
            const auto& reason = argPages.history.reason;
            if (reason == "bad_request" || reason == "identity_rejected") {
                cursor.refused = true;
                return cursor;
            }
            if (reason != "invalid_cursor") {
                cursor.historyBefore = argPages.historyBefore;
                cursor.pageIndex = argPages.history.pageIndex;
            }
        }
        return cursor;
    }
}
