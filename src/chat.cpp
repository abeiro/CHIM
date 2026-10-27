// Implements the chat panel's game-independent parts: command parsing, UTF-8 text
// validation, the render snapshot JSON and the ChatWorker that submits a chat turn,
// polls it and cancels it when needed.

#include "chat.h"

#include "json_http.h"
#include "voice.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <system_error>

namespace chim {
    namespace {
        using json = nlohmann::json;

        constexpr auto REQUEST_PATH = "/api/v1/dialogue/request";
        constexpr auto CANCEL_PATH = "/api/v1/dialogue/cancel";
        constexpr auto HTTP_MAX_TIMEOUT = std::chrono::milliseconds(3000);
        constexpr auto POLL_TIMEOUT = std::chrono::milliseconds(2000);
        constexpr int  MAX_POSTS = 3;
        constexpr auto POST_BACKOFF = std::chrono::milliseconds(250);
        constexpr auto REQUEST_BUDGET = std::chrono::milliseconds(8000);
        constexpr auto CANCEL_BUDGET = std::chrono::milliseconds(6000);
        // Status polls are at least this far apart (at most 2 Hz).
        constexpr auto POLL_INTERVAL = std::chrono::milliseconds(500);
        // The server's maximum turn TTL (generation, TTS and playback). The native
        // turn deadline starts before the first POST and is only ever shortened
        // by returned expires_in_ms values.
        constexpr auto          TURN_TTL = std::chrono::milliseconds(180000);
        constexpr std::uint64_t MAX_REVISION = 9007199254740991ULL;
        constexpr std::uint64_t MAX_LOAD_GENERATION = 4294967295ULL;
        constexpr auto          TURN_SCHEMA = "chim.dialogue_turn/1";

        // Returns a string member, or nullptr when it is missing or not a string.
        const std::string* stringMember(const json& argObject, const char* argKey) {
            const auto it = argObject.find(argKey);
            return it != argObject.end() && it->is_string() ? &it->get_ref<const std::string&>() : nullptr;
        }

        // A JSON integer in [1, argMax], or 0 for anything else.
        std::uint64_t positiveInteger(const json& argValue, std::uint64_t argMax) {
            if (argValue.is_number_unsigned()) {
                const auto value = argValue.get<std::uint64_t>();
                return value <= argMax ? value : 0;
            }
            if (argValue.is_number_integer()) {
                const auto value = argValue.get<std::int64_t>();
                return value >= 1 && static_cast<std::uint64_t>(value) <= argMax ? static_cast<std::uint64_t>(value) : 0;
            }
            return 0;
        }

        // A revision member in [1, MAX_REVISION], or 0 when missing or out of range.
        std::uint64_t revisionMember(const json& argObject, const char* argKey) {
            const auto it = argObject.find(argKey);
            return it != argObject.end() ? positiveInteger(*it, MAX_REVISION) : 0;
        }

        // Server codes and statuses copied into logs and UI decisions: 1-40 of A-Z a-z 0-9 _.
        std::string safeCode(const std::string* argCode) {
            if (!argCode || argCode->empty() || argCode->size() > 40 ||
                !std::all_of(argCode->begin(), argCode->end(), [](char c) {
                    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
                })) {
                return {};
            }
            return *argCode;
        }

        // Exact non-negative JSON integer member no greater than argMax.
        bool unsignedMember(const json& argObject, const char* argKey, std::uint64_t argMax, std::uint64_t& argValue) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end()) {
                return false;
            }
            if (it->is_number_unsigned()) {
                argValue = it->get<std::uint64_t>();
            } else if (it->is_number_integer()) {
                const auto value = it->get<std::int64_t>();
                if (value < 0) {
                    return false;
                }
                argValue = static_cast<std::uint64_t>(value);
            } else {
                return false;
            }
            return argValue <= argMax;
        }

        // A reference ID as 8 uppercase hex digits, as the server expects.
        std::string ridHex(std::uint32_t argRid) {
            char buffer[9]{};
            std::snprintf(buffer, sizeof(buffer), "%08X", argRid);
            return buffer;
        }

        // Gateway statuses (502/503/504): the same request may be sent again.
        bool transientStatus(int argStatus) {
            return argStatus == 502 || argStatus == 503 || argStatus == 504;
        }

        // The turn statuses the server can report; any other value means the body is not trusted.
        bool knownTurnStatus(const std::string& argStatus) {
            return argStatus == "capture_pending" || argStatus == "queued" || argStatus == "generating" || argStatus == "ready" ||
                   argStatus == "failed" || argStatus == "cancelled" || argStatus == "replaced" || argStatus == "stale" ||
                   argStatus == "interrupted" || argStatus == "expired";
        }

        // A chim.dialogue_turn/1 body that belongs to one submission.
        struct TurnView {
            std::uint64_t             revision = 0;
            std::string               status;
            std::chrono::milliseconds expiresIn{ 0 };
            std::string               presentation;  // empty, presented or not_presented
            std::string               presentationReason;
            std::string               errorCode;
            bool                      voiced = false;  // reply.speech is present
            bool                      progressive = false;
            bool roleNarration = false;
            bool needsFinalDisplay = false;
            std::string               speechStatus;    // empty until speech_delivery, then spoken or not_spoken
            std::string               speechReason;
            std::string narratorSpeaker;
            std::string narratorText;
        };

        // The turn body only if its schema, turn ID, game instance, client, context
        // revision, load generation, target and player text all equal the
        // submission's, and its turn revision equals argKnownRevision (any positive
        // revision while argKnownRevision is 0). Anything else is not this turn.
        std::optional<TurnView> readTurn(const json& argTurn, const ChatSubmission& argSubmission, std::uint64_t argKnownRevision) {
            if (!argTurn.is_object()) {
                return std::nullopt;
            }
            const auto&   ctx = argSubmission.context;
            const auto*   schema = stringMember(argTurn, "schema");
            const auto*   turnId = stringMember(argTurn, "turn_id");
            const auto*   instanceId = stringMember(argTurn, "game_instance_id");
            const auto*   clientId = stringMember(argTurn, "client_id");
            const auto*   targetRid = stringMember(argTurn, "target_rid");
            const auto*   playerText = stringMember(argTurn, "player_text");
            const auto target = argTurn.find("target");
            bool targetMatches = targetRid && *targetRid == ridHex(argSubmission.targetRid);
            if (argSubmission.narrator) {
                targetMatches = !argTurn.contains("target_rid") && target != argTurn.end() && target->is_object() && target->size() == 3
                    && stringMember(*target, "kind") && *stringMember(*target, "kind") == "narrator"
                    && stringMember(*target, "narrator_id") && *stringMember(*target, "narrator_id") == argSubmission.narrator->id
                    && revisionMember(*target, "revision") == argSubmission.narrator->revision;
            }
            std::uint64_t contextRevision = 0;
            std::uint64_t loadGeneration = 0;
            std::uint64_t expiresIn = 0;
            if (!schema || *schema != (argSubmission.narrator ? "chim.narrator_turn/1" : TURN_SCHEMA) || !turnId || *turnId != argSubmission.turnId || !instanceId || *instanceId != ctx.instanceId ||
                !clientId || *clientId != ctx.clientId || !targetMatches ||
                !playerText || *playerText != argSubmission.text ||
                !unsignedMember(argTurn, "context_revision", MAX_REVISION, contextRevision) || contextRevision != ctx.revision ||
                !unsignedMember(argTurn, "load_generation", MAX_LOAD_GENERATION, loadGeneration) || loadGeneration != ctx.loadGeneration ||
                !unsignedMember(argTurn, "expires_in_ms", MAX_REVISION, expiresIn)) {
                return std::nullopt;
            }
            TurnView view;
            const auto* mode = stringMember(argTurn, "speech_mode");
            view.progressive = mode && *mode == "segments_v1";
            if (view.progressive != argSubmission.progressiveVoice || (mode && *mode != "segments_v1" && *mode != "single")) {
                return std::nullopt;
            }
            view.voiced = view.progressive;
            view.revision = revisionMember(argTurn, "turn_revision");
            if (view.revision == 0 || (argKnownRevision != 0 && view.revision != argKnownRevision)) {
                return std::nullopt;
            }
            view.status = safeCode(stringMember(argTurn, "status"));
            if (!knownTurnStatus(view.status)) {
                return std::nullopt;
            }
            const auto format = argTurn.find("presentation_format");
            const auto requested = argTurn.find("requested_presentation_format");
            // Segmented chat explicitly negotiated this capability; missing metadata cannot silently downgrade it.
            if (view.progressive && (requested == argTurn.end() || !requested->is_string() || *requested != "narration_voice_v1")) {
                return std::nullopt;
            }
            view.roleNarration = view.progressive && format != argTurn.end() && format->is_string()
                && (*format == "narration_text_v1" || *format == "narration_voice_v1");
            if (view.progressive && (requested != argTurn.end() || view.roleNarration)) {
                if (requested == argTurn.end() || !requested->is_string()
                    || (*requested != "narration_text_v1" && *requested != "narration_voice_v1")
                    || (view.roleNarration && *format == "narration_voice_v1" && *requested != "narration_voice_v1")
                    || ((view.status == "generating" || view.status == "ready")
                        && (format == argTurn.end() || !format->is_string() || (*format != "plain" && !view.roleNarration)))) {
                    return std::nullopt;
                }
            }
            view.expiresIn = std::chrono::milliseconds((std::min)(expiresIn, static_cast<std::uint64_t>(TURN_TTL.count())));
            const auto presentation = argTurn.find("presentation");
            if (presentation != argTurn.end() && !presentation->is_null()) {
                if (!presentation->is_object()) {
                    return std::nullopt;
                }
                view.presentation = safeCode(stringMember(*presentation, "outcome"));
                view.presentationReason = safeCode(stringMember(*presentation, "reason"));
                if (view.roleNarration) {
                    // A final display outcome belongs to this validated turn; missing/unknown observations never imply success.
                    const auto at = presentation->find("at");
                    const auto reason = presentation->find("reason");
                    constexpr std::string_view reasons[] = {"CONTEXT_CHANGED", "TURN_SUPERSEDED", "CANCELLED", "EXPIRED", "TARGET_CHANGED",
                        "TARGET_UNAVAILABLE", "GAME_NOT_READY", "PRESENT_TIMEOUT", "PRESENT_BUSY", "NOT_IN_GAME", "INTERNAL_ERROR"};
                    if (at == presentation->end() || !at->is_string() || at->get_ref<const std::string&>().empty() || reason == presentation->end()
                        || (view.presentation != "presented" && view.presentation != "not_presented")
                        || (view.presentation == "presented" && !reason->is_null())
                        || (view.presentation == "not_presented" && (!reason->is_string()
                            || std::find(std::begin(reasons), std::end(reasons), view.presentationReason) == std::end(reasons)))) {
                        return std::nullopt;
                    }
                }
            }
            const auto error = argTurn.find("error");
            if (error != argTurn.end() && error->is_object()) {
                view.errorCode = safeCode(stringMember(*error, "code"));
            }
            // A voiced reply settles only with a speech_delivery for this exact speech.
            const auto reply = argTurn.find("reply");
            if (reply != argTurn.end() && reply->is_object()) {
                if (view.progressive && reply->contains("segments") != view.roleNarration) { return std::nullopt; }
                if (view.roleNarration) {
                    const auto* text = stringMember(*reply, "text");
                    const auto* speaker = stringMember(*reply, "speaker_name");
                    const auto* targetName = target != argTurn.end() && target->is_object() ? stringMember(*target, "name") : nullptr;
                    if (!text || !speaker || !targetName || *speaker != *targetName || speaker->empty() || speaker->size() > 1024
                        || !reply->contains("segments") || (reply->contains("speech") && !(*reply)["speech"].is_null())) { return std::nullopt; }
                    const auto roles = readNarrationDisplay(dumpJson((*reply)["segments"]), *text);
                    if (!roles) { return std::nullopt; }
                    view.needsFinalDisplay = *format == "narration_text_v1" && std::any_of(roles->begin(), roles->end(),
                        [](const DisplaySegment& role) { return role.kind == "narration"; });
                }
                if (argSubmission.narrator) {
                    const auto* speaker = stringMember(*reply, "speaker_name");
                    const auto* text = stringMember(*reply, "text");
                    if (reply->size() != 2 || !speaker || speaker->empty() || speaker->size() > 1024 || !text || text->empty() || text->size() > 16384) {
                        return std::nullopt;
                    }
                    view.narratorSpeaker = *speaker;
                    view.narratorText = *text;
                }
                const auto speech = reply->find("speech");
                if (speech != reply->end() && !speech->is_null()) {
                    const auto* speechId = speech->is_object() ? stringMember(*speech, "speech_id") : nullptr;
                    if (!speechId || speechId->empty()) {
                        return std::nullopt;
                    }
                    view.voiced = true;
                    const auto delivery = argTurn.find("speech_delivery");
                    if (delivery != argTurn.end() && !delivery->is_null()) {
                        if (!delivery->is_object()) {
                            return std::nullopt;
                        }
                        const auto* deliveredId = stringMember(*delivery, "speech_id");
                        const auto* deliveredTurn = stringMember(*delivery, "turn_id");
                        const auto  status = safeCode(stringMember(*delivery, "status"));
                        if (!deliveredId || *deliveredId != *speechId || !deliveredTurn || *deliveredTurn != argSubmission.turnId ||
                            (status != "spoken" && status != "not_spoken")) {
                            return std::nullopt;
                        }
                        view.speechStatus = status;
                        view.speechReason = safeCode(stringMember(*delivery, "reason"));
                    }
                }
            }
            return view;
        }

        // The settled outcome of a validated turn, or empty while it is still
        // live. A completed presentation is checked first: it reads expires_in_ms 0.
        std::string terminalOutcome(const TurnView& argView, std::string& argDetail) {
            if (argView.status == "ready") {
                if (argView.voiced) {
                    // A voiced turn settles only with its matching speech delivery,
                    // whatever its text presentation (none, lost, presented or not).
                    if (argView.speechStatus.empty()) {
                        return {};
                    }
                    if (argView.speechStatus == "spoken" && argView.needsFinalDisplay) {
                        if (argView.presentation == "not_presented") {
                            argDetail = argView.presentationReason;
                            return "not_presented";
                        }
                        if (argView.presentation != "presented") { return {}; }
                    }
                    argDetail = argView.speechReason;
                    return argView.speechStatus;
                }
                if (argView.presentation == "presented" || argView.presentation == "not_presented") {
                    argDetail = argView.presentationReason;
                    return argView.presentation;
                }
                return {};
            }
            if (argView.status == "failed") {
                argDetail = argView.errorCode;
                return "failed";
            }
            if (argView.status == "expired") {
                argDetail = "expired";
                return "timeout";
            }
            if (argView.status == "cancelled" || argView.status == "replaced" || argView.status == "stale" || argView.status == "interrupted") {
                argDetail = argView.status;
                return "ended";
            }
            return {};
        }

        // The time left before argDeadline, capped at argMax and never below 1 ms.
        std::chrono::milliseconds boundedTimeout(std::chrono::steady_clock::time_point argDeadline, std::chrono::milliseconds argMax) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(argDeadline - std::chrono::steady_clock::now());
            // A zero max timeout would mean unbounded in cpp-httplib, so at least 1 ms.
            return (std::max)(std::chrono::milliseconds(1), (std::min)(argMax, left));
        }
    }

    // True when the turn ID starts with the chat prefix.
    bool isChatTurn(std::string_view argTurnId) {
        return argTurnId.size() >= CHAT_TURN_PREFIX.size() && argTurnId.compare(0, CHAT_TURN_PREFIX.size(), CHAT_TURN_PREFIX) == 0;
    }

    // Applies the server's chat text rule while decoding UTF-8 by hand: 1-500 code points,
    // no C0 controls or DEL, and at least one character that is not a plain space.
    // Overlong forms, surrogates, truncated sequences and values above U+10FFFF are rejected.
    bool validChatText(std::string_view argText) {
        std::size_t codePoints = 0;
        bool        visible = false;
        for (std::size_t i = 0; i < argText.size();) {
            const auto    lead = static_cast<unsigned char>(argText[i]);
            std::uint32_t cp = 0;
            std::size_t   length = 0;
            if (lead < 0x80) {
                cp = lead;
                length = 1;
            } else if (lead >= 0xC2 && lead <= 0xDF) {
                cp = lead & 0x1F;
                length = 2;
            } else if (lead >= 0xE0 && lead <= 0xEF) {
                cp = lead & 0x0F;
                length = 3;
            } else if (lead >= 0xF0 && lead <= 0xF4) {
                cp = lead & 0x07;
                length = 4;
            } else {
                return false;
            }
            if (i + length > argText.size()) {
                return false;
            }
            for (std::size_t k = 1; k < length; ++k) {
                const auto next = static_cast<unsigned char>(argText[i + k]);
                if ((next & 0xC0) != 0x80) {
                    return false;
                }
                cp = (cp << 6) | (next & 0x3F);
            }
            // Overlong forms, surrogates and values above U+10FFFF are invalid UTF-8.
            if ((length == 3 && cp < 0x800) || (length == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF)) {
                return false;
            }
            if (cp < 0x20 || cp == 0x7F) {
                return false;
            }
            if (cp != 0x20) {
                visible = true;
            }
            if (++codePoints > MAX_CHAT_TEXT_CODE_POINTS) {
                return false;
            }
            i += length;
        }
        return codePoints > 0 && visible;
    }

    // Parses page commands strictly: only send may carry text and only Open Mic intents carry stateGeneration.
    // Session and state tokens must be positive safe integers. Anything else
    // returns a command with INVALID, which the caller ignores.
    ChatCommand parseChatCommand(std::string_view argJson) {
        ChatCommand command;
        if (argJson.empty() || argJson.size() > MAX_CHAT_COMMAND_BYTES) {
            return command;
        }
        const auto doc = parseBoundedJson(std::string(argJson));
        if (!doc.is_object()) {
            return command;
        }
        for (const auto& item : doc.items()) {
            if (item.key() != "action" && item.key() != "session" && item.key() != "text" && item.key() != "stateGeneration" && item.key() != "narratorId") {
                return command;
            }
        }
        const auto* action = stringMember(doc, "action");
        const auto  session = doc.find("session");
        if (!action || session == doc.end()) {
            return command;
        }
        const auto token = positiveInteger(*session, MAX_CHAT_TOKEN);
        if (token == 0) {
            return command;
        }
        if (*action == "select_narrator") {
            const auto* id = stringMember(doc, "narratorId");
            if (doc.size() != 3 || !id || !validNarratorId(*id)) { return command; }
            command.action = ChatAction::SELECT_NARRATOR;command.session = token;command.narratorId = *id;return command;
        }
        if (*action == "refresh_narrators") {
            if (doc.size() != 2) { return command; }
            command.action = ChatAction::REFRESH_NARRATORS;command.session = token;return command;
        }
        if (doc.contains("narratorId")) { return command; }
        const auto text = doc.find("text");
        const auto state = doc.find("stateGeneration");
        if (*action == "open_mic_arm" || *action == "open_mic_mute" || *action == "open_mic_disarm") {
            if (doc.size() != 3 || text != doc.end() || state == doc.end()) { return command; }
            command.stateGeneration = positiveInteger(*state, MAX_CHAT_TOKEN);
            if (command.stateGeneration == 0) { return ChatCommand{}; }
            command.action = *action == "open_mic_arm" ? ChatAction::OPEN_MIC_ARM : ChatAction::OPEN_MIC_DISARM;
            if (*action == "open_mic_mute") { command.action = ChatAction::OPEN_MIC_MUTE; }
            command.session = token;
            return command;
        }
        if (state != doc.end()) { return command; }
        if (*action == "send") {
            const auto* value = stringMember(doc, "text");
            if (!value || !validChatText(*value)) {
                return command;
            }
            command.text = *value;
            command.action = ChatAction::SEND;
        } else if (*action == "cancel" && text == doc.end()) {
            command.action = ChatAction::CANCEL;
        } else if (*action == "close" && text == doc.end()) {
            command.action = ChatAction::CLOSE;
        } else if (*action == "open_menu" && text == doc.end()) {
            command.action = ChatAction::OPEN_MENU;
        } else {
            return command;
        }
        command.session = token;
        return command;
    }

    // Builds the full snapshot the page renders: session, revision, target, status, message,
    // history and button states. The page script reads these key names, so they must not change.
    std::string renderChatJson(const ChatView& argView) {
        json messages = json::array();
        for (const auto& line : argView.lines) {
            messages.push_back({
                { "id", line.id },
                { "role", line.npc ? "npc" : "player" },
                { "speaker", line.speaker },
                { "text", line.text },
            });
            if (!line.npc && line.fromVoice) {
                messages.back()["input"] = "voice";
            }
            if (!line.segments.empty()) {
                messages.back()["segments"] = json::parse(narrationDisplayJson(line.segments));
            }
        }
        json target = nullptr;
        if (argView.hasTarget) {
            target = argView.narrator ? json{{"kind", "narrator"}, {"narratorId", argView.narrator->id}, {"controlRevision", argView.narrator->revision}, {"name", argView.targetName}}
                : json{{"rid", ridHex(argView.targetRid)}, {"name", argView.targetName}};
        }
        json snapshot = {
            { "session", argView.session },
            { "revision", argView.revision },
            { "visible", argView.visible },
            { "target", target },
            { "status", argView.status },
            { "message", argView.message },
            { "messages", messages },
            { "canSend", argView.canSend },
            { "canCancel", argView.canCancel },
            { "canOpenMenu", argView.canOpenMenu },
            { "voiceInput", {{"busy", argView.voiceInput.busy}, {"state", argView.voiceInput.state}, {"reason", argView.voiceInput.reason}} },
            { "openMic", {{"permitted", argView.openMic.permitted}, {"configured", argView.openMic.configured},
                {"armed", argView.openMic.armed}, {"muted", argView.openMic.muted}, {"canArm", argView.openMic.canArm},
                {"captureAutomatic", argView.openMic.captureAutomatic}, {"generation", argView.openMic.generation},
                {"threshold", argView.openMic.threshold}, {"endDelayMs", argView.openMic.endDelayMs}, {"muteKey", argView.openMic.muteKey},
                {"state", argView.openMic.state}, {"reason", argView.openMic.reason}} },
        };
        if (argView.narratorSelector) {
            snapshot["narratorSelector"] = true;
            snapshot["narrators"] = json::array();
            for (const auto& option : argView.narrators) {
                snapshot["narrators"].push_back({{"narratorId", option.first.id}, {"revision", option.first.revision}, {"name", option.second}});
            }
        }
        return dumpJson(snapshot);
    }

    // Only canonical server-generated UUIDv4 identities are admitted to the nonphysical target branch.
    // The parser is shared by native commands and catalog rows, before any target is stored.
    bool validNarratorId(std::string_view id) {
        if (id.size() != 36 || id[14] != '4' || std::string_view("89ab").find(id[19]) == std::string_view::npos) {
            return false;
        }
        for (std::size_t i = 0; i < id.size(); ++i) {
            if (i == 8 || i == 13 || i == 18 || i == 23) {
                if (id[i] != '-') {
                    return false;
                }
            } else if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'a' && id[i] <= 'f'))) {
                return false;
            }
        }
        return true;
    }

    // A reopened panel keeps counting line IDs, so the page never reuses a row it still holds.
    void ChatPanelModel::openSession(std::string argPlayerName) {
        playerName = std::move(argPlayerName);
        voiceTurn.clear();
        voiceSpeaking = false;
        restartTranscript("");
    }

    // Narrator chat is text only and the panel cancels first, so the voice turn is left as it
    // is. Only narrator selection restarts line IDs.
    void ChatPanelModel::selectNarrator() {
        nextLine = 1;
        restartTranscript("Text only. Saved speech must be off.");
    }

    // A late result or reply finds no owned turn afterwards; a turn the worker still holds
    // keeps blocking Send until it settles.
    ChatPanelModel::ClosedSession ChatPanelModel::closeSession() {
        ClosedSession closed;
        closed.turnId = std::move(activeTurn);
        closed.turnRevision = activeRevision;
        closed.voiceTurnId = std::move(voiceTurn);
        voiceTurn.clear();
        voiceSpeaking = false;
        clearActiveTurn();
        cancellingTurn.clear();
        closed.lines = std::move(lines);
        lines.clear();
        closed.linesDropped = linesDropped;
        linesDropped = false;
        status = "idle";
        message.clear();
        return closed;
    }

    // The worker turn is set with the live turn, so Send stays off until the worker settles it.
    void ChatPanelModel::beginTurn(const std::string& argTurnId, const std::string& argText, bool argFromVoice) {
        activeTurn = argTurnId;
        activeText = argText;
        activeFromVoice = argFromVoice;
        activeRevision = 0;
        workerTurn = argTurnId;
        status = "sending";
        message = "Sending...";
    }

    // Status and message are left for the refusal the panel shows next.
    void ChatPanelModel::withdrawTurn() noexcept {
        clearActiveTurn();
        workerTurn.clear();
    }

    // An error also replaces "sending" or "cancelling", so callers refuse before a turn is owned.
    void ChatPanelModel::showError(const char* argMessage) {
        status = "error";
        message = argMessage;
    }

    // Only a reply still being prepared shows "Speaking..."; a cancelled or ended turn stays as it is.
    bool ChatPanelModel::startSpeaking(const std::string& argTurnId) {
        if (voiceTurn != argTurnId || status != "sending") {
            return false;
        }
        message = "Speaking...";
        voiceSpeaking = true;
        return true;
    }

    // Only clears and moves, so the ending is committed whole.
    void ChatPanelModel::endVoice(const std::string& argTurnId, std::string argStatus, std::string argMessage, std::string argWorkerMessage) noexcept {
        voiceTurn.clear();
        voiceSpeaking = false;
        if (activeTurn == argTurnId) {
            clearActiveTurn();
            status = std::move(argStatus);
            message = !argWorkerMessage.empty() && !workerTurn.empty() ? std::move(argWorkerMessage) : std::move(argMessage);
        }
    }

    // Shared by session open and narrator selection; line IDs are left to the caller.
    void ChatPanelModel::restartTranscript(const char* argIdleMessage) {
        lines.clear();
        linesDropped = false;
        clearActiveTurn();
        cancellingTurn.clear();
        status = "idle";
        message = workerTurn.empty() ? argIdleMessage : "Finishing the previous request...";
    }

    // The newest lines are kept; the page is told when older ones of this session were dropped.
    void ChatPanelModel::appendLine(bool argNpc, std::string argSpeaker, std::string argText, bool argFromVoice) {
        ChatLine line;
        line.id = nextLine++;
        line.npc = argNpc;
        line.speaker = std::move(argSpeaker);
        line.text = std::move(argText);
        line.fromVoice = argFromVoice;
        lines.push_back(std::move(line));
        while (lines.size() > MAX_CHAT_LINES) {
            lines.pop_front();
            linesDropped = true;
        }
    }

    // Only clears, so a committed ending or close cannot fail half way.
    void ChatPanelModel::clearActiveTurn() noexcept {
        activeTurn.clear();
        activeText.clear();
        activeRevision = 0;
    }

    // The worker holds at most one submission, so a turn it still holds also blocks Send.
    bool ChatPanelModel::busy() const {
        return !activeTurn.empty() || !cancellingTurn.empty() || !workerTurn.empty();
    }

    // A spoken reply keeps the panel owned until its local playback settles.
    bool ChatPanelModel::idle() const {
        return !busy() && voiceTurn.empty();
    }

    // Send needs a target, no owned turn and no voice input; Cancel covers voice input or a request being sent.
    void ChatPanelModel::fillView(ChatView& argView, bool argInputBusy) const {
        argView.status = status;
        argView.message = message;
        argView.lines = lines;
        argView.canSend = argView.hasTarget && idle() && !argInputBusy;
        argView.canCancel = argInputBusy || (!activeTurn.empty() && status == "sending");
    }

    // The panel shows "Cancelling..." until the worker settles the turn, or "Request cancelled."
    // when the worker had already settled and only the local playback was left.
    std::optional<ChatPanelModel::CancelledTurn> ChatPanelModel::cancelActiveTurn() {
        if (activeTurn.empty() || status != "sending") {
            return std::nullopt;
        }
        CancelledTurn cancelled;
        cancelled.turnId = std::move(activeTurn);
        cancelled.turnRevision = activeRevision;
        cancelled.voiced = voiceTurn == cancelled.turnId;
        clearActiveTurn();
        voiceTurn.clear();
        voiceSpeaking = false;
        if (workerTurn == cancelled.turnId) {
            cancellingTurn = cancelled.turnId;
            status = "cancelling";
            message = "Cancelling...";
        } else {
            // The worker already settled (a voiced reply whose status poll
            // ended first): only the local playback remained.
            status = "cancelled";
            message = "Request cancelled.";
        }
        return cancelled;
    }

    // An accepted result records the server revision and the player's line; a settled result
    // releases the worker turn and sets the panel status and message. A voiced turn that is
    // still being spoken is left to its playback. A turn this panel no longer owns is only
    // fenced (accepted) or released (settled), so a late result never reaches a newer turn.
    std::uint64_t ChatPanelModel::applyResult(const ChatResult& argResult, bool argSessionOpen) {
        const bool owned = !activeTurn.empty() && activeTurn == argResult.turnId;
        if (argResult.stage == ChatResult::Stage::ACCEPTED) {
            if (!owned) {
                // Cancelled or closed before acceptance: also fence it locally.
                return argResult.turnRevision;
            }
            if (activeRevision == 0) {
                activeRevision = argResult.turnRevision;
                appendLine(false, playerName, activeText, activeFromVoice);
                message = "Waiting for a reply...";
            }
            return 0;
        }
        if (workerTurn == argResult.turnId) {
            workerTurn.clear();
        }
        const auto& outcome = argResult.outcome;
        const auto  detail = argResult.detail.empty() ? std::string() : " (" + argResult.detail + ")";
        if (owned && voiceTurn == argResult.turnId) {
            // The reply is still being spoken here: only the local playback
            // ends this turn, so a server status cannot re-enable Send.
        } else if (owned) {
            clearActiveTurn();
            status = "error";
            if (outcome == "presented" || outcome == "spoken") {
                status = "idle";
                message.clear();
            } else if (outcome == "not_spoken") {
                message = "The reply could not be spoken" + detail + ".";
            } else if (outcome == "cancelled") {
                status = "cancelled";
                message = "Request cancelled.";
            } else if (outcome == "refused_rate") {
                message = "Too many messages. Wait a moment and send again.";
            } else if (outcome == "refused_stale") {
                message = "The game changed before the message was accepted. Send again.";
            } else if (argResult.detail == "NARRATOR_VOICE_UNAVAILABLE") {
                message = "Narrator voice is unavailable. Explicitly disable this character's speech setting in the editor for text-only chat. Saved settings were not changed.";
            } else if (argResult.detail == "NARRATOR_SETTINGS_UNAVAILABLE") {
                message = "This narrator's saved model/settings are unavailable. Check the character editor.";
            } else if (argResult.detail == "narrator_changed" || argResult.detail == "narrator_unavailable") {
                message = "The narrator changed or was archived. Refresh the narrator selection.";
            } else if (argResult.detail == "NARRATION_PROGRESSIVE_UNSUPPORTED") {
                message = "This server cannot combine narration with progressive speech. Update the server before sending again.";
            } else if (outcome == "refused") {
                message = "The server refused the message" + detail + ".";
            } else if (outcome == "unreachable") {
                message = "Could not reach the CHIM server.";
            } else if (outcome == "timeout") {
                message = "No reply arrived in time.";
            } else if (argResult.detail == "NARRATION_ACTION_UNSUPPORTED") {
                message = "Text-only narration cannot yet be combined with this action offer. No reply was generated.";
            } else if (argResult.detail == "STRUCTURED_OUTPUT_UNSUPPORTED") {
                message = "This provider endpoint does not support text-only narration. No reply was generated.";
            } else if (outcome == "failed" && argResult.detail == "response_too_large") {
                message = "The server reply was too large to process.";
            } else if (outcome == "failed") {
                message = "No reply was generated" + detail + ".";
            } else if (outcome == "not_presented") {
                message = "The reply could not be shown" + detail + ".";
            } else {
                message = "The request ended" + detail + ".";
            }
        } else if (!cancellingTurn.empty() && cancellingTurn == argResult.turnId) {
            cancellingTurn.clear();
            status = "cancelled";
            message = "Request cancelled.";
        } else if (argSessionOpen && activeTurn.empty() && cancellingTurn.empty() && status == "idle") {
            // A previous session's request settled: the panel can send now.
            message.clear();
        }
        return 0;
    }

    // Full cumulative prefixes always include dialogue; an aside-only delta never relaxes the
    // full-reply reader. A continuation must grow the exact row of this accepted, spoken turn
    // with the same speaker and an unchanged prefix of segments; anything else is refused.
    const char* ChatPanelModel::checkReply(const TurnFences& argFences, const std::string& argSpeaker, const std::string& argText, bool argVoiced,
        bool argContinuation, const std::vector<DisplaySegment>& argSegments, ChatLine*& argRoleLine) {
        argRoleLine = nullptr;
        if (!argSegments.empty()) {
            if (!readNarrationDisplay(narrationDisplayJson(argSegments), argText)) {
                return "INTERNAL_ERROR";
            }
            if (argContinuation) {
                const auto line = std::find_if(lines.begin(), lines.end(), [&](const ChatLine& argLine) { return argLine.id == roleLineId; });
                if (!argVoiced || activeRevision != argFences.turnRevision || voiceTurn != argFences.turnId
                    || line == lines.end() || !line->npc || roleSpeaker != argSpeaker
                    || argSegments.size() < line->segments.size()
                    || !std::equal(line->segments.begin(), line->segments.end(), argSegments.begin(), [](const DisplaySegment& argShown, const DisplaySegment& argNew) {
                        return argShown.kind == argNew.kind && argShown.text == argNew.text;
                    })) {
                    return "CANCELLED";
                }
                argRoleLine = &*line;
            }
        } else if (argContinuation && roleLineId != 0) {
            return "CANCELLED";
        }
        return nullptr;
    }

    // A reply that arrived before its acceptance result first adds the player's line. A voiced
    // reply keeps the turn owned (Cancel available, Send off) until the local playback settles;
    // a text reply ends the turn here.
    void ChatPanelModel::recordReply(ChatLine* argRoleLine, const TurnFences& argFences, const std::string& argSpeaker, std::string argDisplaySpeaker,
        std::string argDisplayText, bool argVoiced, const std::vector<DisplaySegment>& argSegments) {
        if (!argRoleLine && activeRevision == 0) {
            appendLine(false, playerName, activeText, activeFromVoice);
        }
        if (argRoleLine) {
            // Keep the stable row ID; the page's existing keyed renderer updates inert tagged spans once.
            argRoleLine->text = std::move(argDisplayText);
            argRoleLine->segments = argSegments;
        } else {
            appendLine(true, std::move(argDisplaySpeaker), std::move(argDisplayText));
            lines.back().segments = argSegments;
            roleLineId = argSegments.empty() ? 0 : lines.back().id;
            roleSpeaker = argSegments.empty() ? std::string() : argSpeaker;
        }
        if (argVoiced) {
            activeRevision = argFences.turnRevision;
            voiceTurn = argFences.turnId;
            voiceSpeaking = false;
            status = "sending";
            message = "Preparing voice...";
        } else {
            clearActiveTurn();
            status = "idle";
            message.clear();
        }
    }

    // Catalog reads and sends share one worker slot, so no extra thread or unbounded request queue is introduced.
    bool ChatWorker::requestNarrators(ContextSnapshot context, std::uint64_t session,
                                 std::function<void(ContextSnapshot, std::uint64_t, std::vector<std::pair<NarratorTarget, std::string>>, std::string)> notify) {
        std::lock_guard lock(memberMutex);
        if (memberJob || memberCatalog || memberStopping || !memberWorker.joinable()) {
            return false;
        }
        memberCatalog = CatalogJob{std::move(context), session, std::move(notify)};
        memberCv.notify_all();
        return true;
    }

    // Read only identity/control metadata; correlation and every row are checked before the native owner receives it.
    // Release the worker slot before notifying; a late callback still carries its original panel session.
    void ChatWorker::fetchNarrators(const CatalogJob& job) {
        std::vector<std::pair<NarratorTarget, std::string>> options;
        std::string error = "NARRATORS_UNAVAILABLE";
        try {
            const auto& ctx = job.context;
            auto client = makeApiClient(memberApiBase, std::chrono::milliseconds(3000));
            const auto response = client.Post("/api/v1/game/narrators/list",
                                              dumpJson({{"capability", "prisma_narrator_text_v1"},
                                                        {"client_id", ctx.clientId},
                                                        {"game_instance_id", ctx.instanceId},
                                                        {"context_revision", ctx.revision},
                                                        {"load_generation", ctx.loadGeneration}}),
                                              "application/json");
            if (response && response->status == 200) {
                const auto doc = parseBoundedJson(response->body);
                const auto c = doc.find("context");
                const auto list = doc.find("narrators");
                std::uint64_t load = 0;
                if (doc.is_object() && doc.value("schema", "") == "chim.native_narrators/1" && doc.value("capability", "") == "prisma_narrator_text_v1" &&
                    c != doc.end() && c->is_object() && c->value("client_id", "") == ctx.clientId && c->value("game_instance_id", "") == ctx.instanceId &&
                    revisionMember(*c, "context_revision") == ctx.revision && unsignedMember(*c, "load_generation", MAX_LOAD_GENERATION, load) &&
                    load == ctx.loadGeneration && c->value("state", "") == "ready" && list != doc.end() && list->is_array() && list->size() <= 128) {
                    error.clear();
                    for (const auto& row : *list) {
                        const auto* id = row.is_object() ? stringMember(row, "narrator_id") : nullptr;
                        const auto* name = row.is_object() ? stringMember(row, "display_name") : nullptr;
                        const auto revision = revisionMember(row, "revision");
                        if (!row.is_object() || row.size() != 3 || !id || !validNarratorId(*id) || !name || name->empty() || name->size() > 320 ||
                            revision == 0 || std::any_of(options.begin(), options.end(), [&](const auto& old) { return old.first.id == *id; })) {
                            error = "INVALID_NARRATOR_CATALOG";
                            break;
                        }
                        options.push_back({NarratorTarget{*id, revision}, *name});
                    }
                }
            }
        } catch (...) {
            error = "NARRATORS_UNAVAILABLE";
        }
        if (!error.empty()) {
            options.clear();
        }
        {
            std::lock_guard lock(memberMutex);
            memberCatalog.reset();
        }
        if (!memberStopping) {
            try {
                job.notify(job.context, job.session, std::move(options), std::move(error));
            } catch (...) {
                memberLog.write("narrator_catalog_callback_failed");
            }
        }
    }

    // Stores the settings and the result callback; start() launches the worker.
    ChatWorker::ChatWorker(std::string argApiBase, Log& argLog, std::function<void(const ChatResult&)> argNotify) :
        memberApiBase(std::move(argApiBase)),
        memberLog(argLog),
        memberNotify(std::move(argNotify)) {}

    // Stops and joins the worker before the callback's owner goes away.
    ChatWorker::~ChatWorker() {
        stop();
    }

    // Starts the worker once; a thread creation failure is logged and returns false.
    bool ChatWorker::start() {
        if (memberWorker.joinable()) {
            return true;
        }
        memberStopping = false;
        try {
            // The thread entry catches any exception escaping run(); recovery can still
            // terminate in MSVC Debug builds (see abandonAfterAbort). An
            // aborted worker closes submit() and settles the submission it still owned.
            memberWorker = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    memberStopping = true;
                    memberLog.writeFailure("chat_worker_aborted", {}, {}, std::current_exception());
                    abandonAfterAbort();
                }
            });
        } catch (const std::system_error& e) {
            memberLog.write("chat_worker_start_failed", "code=" + std::to_string(e.code().value()));
            return false;
        }
        return true;
    }

    // Sets the stop flag under the mutex, wakes the worker and joins it. An HTTP exchange
    // in progress finishes first; each one is bounded.
    void ChatWorker::stop() {
        if (!memberWorker.joinable()) {
            return;
        }
        {
            std::lock_guard lock(memberMutex);
            memberStopping = true;
            memberCatalog.reset(); // A stopped selector read is never replayed after a later start.
        }
        memberCv.notify_all();
        memberWorker.join();
        memberLog.write("chat_worker_stopped");
    }

    // Accepts a new submission only when no other one is in progress and the worker is running.
    bool ChatWorker::submit(ChatSubmission argSubmission) {
        argSubmission.progressiveVoice = !argSubmission.narrator && memberProgressiveVoice;
        {
            std::lock_guard lock(memberMutex);
            if (memberJob || memberCatalog || memberStopping || !memberWorker.joinable()) {
                return false;
            }
            memberJob = Job{ std::move(argSubmission), false };
        }
        memberCv.notify_all();
        return true;
    }

    // Marks the current submission as cancelled if it has this turn ID, then wakes the worker; never waits.
    void ChatWorker::cancel(const std::string& argTurnId) {
        {
            std::lock_guard lock(memberMutex);
            if (!memberJob || memberJob->submission.turnId != argTurnId) {
                return;
            }
            memberJob->cancelled = true;
        }
        memberCv.notify_all();
    }

    // True when the worker is stopping or this submission was cancelled locally.
    bool ChatWorker::cancelled(const std::string& argTurnId) {
        std::lock_guard lock(memberMutex);
        return memberStopping || (memberJob && memberJob->submission.turnId == argTurnId && memberJob->cancelled);
    }

    // True only when this submission was cancelled locally, not merely because the worker is stopping.
    bool ChatWorker::cancelRequested(const std::string& argTurnId) {
        std::lock_guard lock(memberMutex);
        return memberJob && memberJob->submission.turnId == argTurnId && memberJob->cancelled;
    }

    // Sleeps up to argWait, waking early on a cancellation of this submission or on stop.
    bool ChatWorker::waitCancelled(const std::string& argTurnId, std::chrono::milliseconds argWait) {
        std::unique_lock lock(memberMutex);
        return memberCv.wait_for(lock, argWait, [&]() { return memberStopping.load() || (memberJob && memberJob->submission.turnId == argTurnId && memberJob->cancelled); });
    }

    // Sleeps up to argWait, waking early only on stop.
    bool ChatWorker::waitStopping(std::chrono::milliseconds argWait) {
        std::unique_lock lock(memberMutex);
        return memberCv.wait_for(lock, argWait, [&]() { return memberStopping.load(); });
    }

    // Passes a result to the owner; any exception from the callback is logged so it never ends the worker.
    void ChatWorker::notify(ChatResult argResult) {
        try {
            memberNotify(argResult);
        } catch (...) {
            memberLog.writeFailure("chat_notify_error", "turn_id=", argResult.turnId, std::current_exception());
        }
    }

    // Worker loop: waits for a submission and follows it to the end. If processing throws
    // any exception before the result was reported, the turn may exist on the server, so
    // it is cancelled (when it was posted) and settled as unreachable. The recovery runs
    // after the handler; its log lines, cancel and notify do not throw, the slot is
    // cleared first, the turn ID is moved rather than copied and "unreachable" fits the
    // short-string buffer, so in the Release build the result normally needs no
    // allocation. Recovery is best effort: a Debug build, a real out-of-memory failure
    // or a failing mutex can still stop the owner from being told. Copying the submission
    // out of the slot can still fail before processing starts; that reaches the thread
    // entry with the slot still held.
    void ChatWorker::run() {
        while (true) {
            ChatSubmission submission;
            std::optional<CatalogJob> catalog;
            {
                std::unique_lock lock(memberMutex);
                memberCv.wait(lock, [this]() { return memberStopping.load() || memberJob.has_value() || memberCatalog.has_value(); });
                if (memberStopping) {
                    return;
                }
                if (memberCatalog) { catalog = memberCatalog; }
                else { submission = memberJob->submission; }
            }
            if (catalog) {
                fetchNarrators(*catalog);
                continue;
            }
            Progress           progress;
            std::exception_ptr error;
            try {
                process(submission, progress);
            } catch (...) {
                error = std::current_exception();
            }
            if (!error) {
                continue;
            }
            memberLog.writeFailure("chat_worker_error", "turn_id=", submission.turnId, error);
            if (progress.settled) {
                continue;
            }
            // The outcome is unknown; the turn may exist on the server. Cancel
            // the original submission (bounded) before the job is dropped.
            if (progress.posted && !memberStopping) {
                try {
                    sendCancel(submission);
                } catch (...) {
                    memberLog.writeFailure("chat_cancel_error", "turn_id=", submission.turnId, std::current_exception());
                }
            }
            {
                std::lock_guard lock(memberMutex);
                if (memberJob && memberJob->submission.turnId == submission.turnId) {
                    memberJob.reset();
                }
            }
            ChatResult result;
            result.turnId = std::move(submission.turnId);
            result.outcome = "unreachable";
            notify(std::move(result));
        }
    }

    // Recovery after the worker loop ended with an exception. Under the worker mutex it sets
    // the stop flag and takes the held submission, so a racing submit() either failed while
    // the slot was held or sees the flag; whoever clears the slot reports it, so the owner
    // gets one settled result. The taken submission is settled as unreachable, the same
    // outcome as a failed process(). No HTTP runs here: the loop can only end this way
    // outside process(), either before the submission was posted, or in run()'s recovery
    // after its bounded cancellation was already attempted; a turn the server still holds
    // ends with the server's turn TTL. Every step, including building the result, runs inside
    // one catch-all, so ordinary throwing setup or settlement is caught. That is not a
    // no-terminate guarantee: in MSVC Debug builds the noexcept std::string move allocates a
    // container proxy and calls std::terminate if that allocation fails, and the
    // optional<Job> swap and the ChatResult move both hit it, so Debug chat recovery can
    // still terminate inside the library. If the mutex fails (stage=take), the
    // submission stays held; if the result cannot be built (stage=settle), the owner is not
    // told. Either is logged, and the stop flag is set regardless, so submit() stays closed.
    void ChatWorker::abandonAfterAbort() noexcept {
        const char* stage = "take";
        try {
            std::optional<Job> job;
            {
                std::lock_guard lock(memberMutex);
                memberStopping = true;
                job.swap(memberJob);
            }
            if (!job) {
                return;
            }
            stage = "settle";
            try {
                memberLog.write("chat_worker_recovered", "turn_id=" + job->submission.turnId + " outcome=unreachable");
            } catch (...) {
                // The line could not be built; the result below is still delivered.
            }
            ChatResult result;
            result.turnId = std::move(job->submission.turnId);
            result.outcome = "unreachable";
            notify(std::move(result));
        } catch (...) {
            memberStopping = true;
            memberLog.writeFailure("chat_recovery_error", "stage=", stage, std::current_exception());
        }
    }

    // Follows one submission: posts it with bounded retries, reports the accepted turn, then
    // polls it until a terminal state, a local cancellation or the turn deadline. Every exit
    // settles exactly once, and a turn the server may still hold is cancelled with its
    // original fences.
    void ChatWorker::process(const ChatSubmission& argSubmission, Progress& argProgress) {
        const auto& id = argSubmission.turnId;
        const auto  fields = "turn_id=" + id;
        ChatResult  result;
        result.turnId = id;
        const auto settle = [&]() {
            memberLog.write("chat_settled", fields + " outcome=" + result.outcome + (result.detail.empty() ? std::string() : " detail=" + result.detail));
            {
                std::lock_guard lock(memberMutex);
                memberJob.reset();
            }
            argProgress.settled = true;
            notify(result);
        };

        if (cancelled(id)) {
            // Never sent: nothing exists on the server.
            result.outcome = "cancelled";
            settle();
            return;
        }

        const auto& ctx = argSubmission.context;
        json request = {
             { "turn_id", id },
             { "client_id", ctx.clientId },
             { "game_instance_id", ctx.instanceId },
             { "context_revision", ctx.revision },
             { "load_generation", ctx.loadGeneration },
             { "target_rid", ridHex(argSubmission.targetRid) },
             { "text", argSubmission.text },
        };
        if (argSubmission.narrator) {
            request.erase("target_rid");
            request["capability"] = "prisma_narrator_text_v1";
            request["narrator_id"] = argSubmission.narrator->id;
            request["expected_narrator_revision"] = argSubmission.narrator->revision;
        } else if (argSubmission.progressiveVoice) {
            request["speech_mode"] = "segments_v1";
            request["presentation_format"] = "narration_voice_v1";
        } else {
            request["presentation_format"] = "narration_voice_v1";
        }
        const auto serialized = dumpJson(request);

        // One turn deadline for the whole submission, anchored before the first
        // POST. A returned expires_in_ms is applied from the start of the request
        // that carried it, so network transit never extends it; it only shrinks.
        const auto start = std::chrono::steady_clock::now();
        auto       turnDeadline = start + TURN_TTL;
        const auto shorten = [&](std::chrono::steady_clock::time_point argRequestStart, const TurnView& argView) {
            turnDeadline = (std::min)(turnDeadline, argRequestStart + argView.expiresIn);
        };

        // The same bytes are re-sent at most MAX_POSTS times on a transport
        // error or 502/503/504 (the server answers an identical retry with 200),
        // but never after a local cancellation or while stopping. An oversized
        // acknowledgement (a retry can echo the whole progressed turn) is a
        // definite refusal and ends the attempts.
        const auto              deadline = start + REQUEST_BUDGET;
        std::optional<TurnView> ack;
        bool                    ackMismatch = false;
        bool                    ackTooLarge = false;
        for (int attempt = 1; attempt <= MAX_POSTS; ++attempt) {
            const auto requestStart = std::chrono::steady_clock::now();
            argProgress.posted = true;
            const auto response = postTurnRequest(memberApiBase, boundedTimeout(deadline, HTTP_MAX_TIMEOUT),
                argSubmission.narrator ? "/api/v1/dialogue/narrators/request" : REQUEST_PATH, serialized);
            const auto attemptField = " attempt=" + std::to_string(attempt);
            if (response.tooLarge) {
                ackTooLarge = true;
                memberLog.write("chat_request_response_too_large", fields + attemptField + " limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES));
                break;
            }
            if (response.status == 200 || response.status == 201) {
                const auto doc = parseBoundedJson(response.body);
                const auto turn = doc.is_object() ? doc.find("turn") : doc.end();
                if (turn != doc.end()) {
                    ack = readTurn(*turn, argSubmission, 0);
                }
                if (ack) {
                    shorten(requestStart, *ack);
                    result.turnRevision = ack->revision;
                    memberLog.write("chat_request_accepted", fields + attemptField + " http_status=" + std::to_string(response.status) +
                                                            " turn_revision=" + std::to_string(ack->revision) + " status=" + ack->status);
                } else {
                    ackMismatch = true;
                    memberLog.write("chat_request_ack_mismatch", fields + attemptField + " http_status=" + std::to_string(response.status));
                }
                break;
            }
            if (response.status != 0 && !transientStatus(response.status)) {
                const auto doc = parseBoundedJson(response.body);
                if (doc.is_object()) {
                    const auto error = doc.find("error");
                    if (error != doc.end() && error->is_object()) {
                        result.detail = safeCode(stringMember(*error, "code"));
                    } else {
                        result.detail = safeCode(stringMember(doc, "error"));
                    }
                }
                if (response.status == 429) {
                    result.outcome = "refused_rate";
                } else if (response.status == 409) {
                    result.outcome = "refused_stale";
                } else {
                    result.outcome = "refused";
                }
                memberLog.write("chat_request_refused", fields + attemptField + " http_status=" + std::to_string(response.status));
                settle();
                return;
            }
            memberLog.write("chat_request_failed", fields + attemptField +
                                                  (response.status != 0 ? " http_status=" + std::to_string(response.status) : " error=" + httplib::to_string(response.error)));
            if (attempt == MAX_POSTS || deadline - std::chrono::steady_clock::now() < POST_BACKOFF + std::chrono::milliseconds(200)) {
                break;
            }
            // Interruptible backoff: a cancellation or stop ends the retries.
            if (waitCancelled(id, POST_BACKOFF)) {
                memberLog.write("chat_request_retry_stopped", fields + attemptField + (memberStopping ? " reason=stopping" : " reason=cancelled"));
                break;
            }
        }

        if (!ack) {
            // No valid acknowledgement, so no revision is reported. The server may
            // still hold this turn under its original ID and fences: cancel that
            // original submission best-effort and never resubmit it.
            if (!memberStopping) {
                sendCancel(argSubmission);
            }
            if (cancelRequested(id)) {
                result.outcome = "cancelled";
                result.detail.clear();
            } else if (ackMismatch) {
                result.outcome = "failed";
                result.detail = "invalid_ack";
            } else if (ackTooLarge) {
                result.outcome = "failed";
                result.detail = "response_too_large";
            } else {
                result.outcome = "unreachable";
            }
            settle();
            return;
        }
        {
            // Reported even when cancelled meanwhile, so the owner can fence the
            // revision locally; the cancellation below still wins.
            ChatResult acceptedResult;
            acceptedResult.stage = ChatResult::Stage::ACCEPTED;
            acceptedResult.turnId = id;
            acceptedResult.turnRevision = result.turnRevision;
            notify(std::move(acceptedResult));
        }

        // Polls only this live turn, at most twice per second, until a terminal
        // state, a local cancellation or the turn deadline.
        std::string outcome;
        std::string detail;
        if (!cancelled(id)) {
            outcome = terminalOutcome(*ack, detail);
        }
        bool narratorAttempted = false;
        bool pollFailureLogged = false;
        bool pollMismatchLogged = false;
        bool responseTooLarge = false;
        std::optional<ProgressiveNarrationView> roleState;
        // An oversized turn or line list is a definite refusal: polling stops once instead of retrying to the deadline.
        const auto refuseTooLarge = [&](const char* argResource) {
            responseTooLarge = true;
            memberLog.write("chat_poll_response_too_large", fields + " resource=" + argResource + " limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES));
        };
        while (outcome.empty()) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(turnDeadline - std::chrono::steady_clock::now());
            if (waitCancelled(id, (std::max)(std::chrono::milliseconds(0), (std::min)(POLL_INTERVAL, left)))) {
                break;
            }
            if (std::chrono::steady_clock::now() >= turnDeadline) {
                break;
            }
            const auto pollStart = std::chrono::steady_clock::now();
            const auto response = getTurnResource(memberApiBase, boundedTimeout(turnDeadline, POLL_TIMEOUT), "/api/v1/dialogue/turns/" + id);
            if (response.tooLarge) {
                refuseTooLarge("turn");
                break;
            }
            if (response.status != 200) {
                if (!pollFailureLogged) {
                    pollFailureLogged = true;
                    memberLog.write("chat_poll_failed", fields + (response.status != 0 ? " http_status=" + std::to_string(response.status) : " error=" + httplib::to_string(response.error)));
                }
                continue;
            }
            auto view = readTurn(parseBoundedJson(response.body), argSubmission, result.turnRevision);
            if (!view) {
                if (!pollMismatchLogged) {
                    pollMismatchLogged = true;
                    memberLog.write("chat_poll_mismatch", fields);
                }
                continue;
            }
            if (view->progressive && (view->status == "ready" || (view->roleNarration && view->status == "generating"))) {
                const auto linesResponse = getTurnResource(memberApiBase, boundedTimeout(turnDeadline, POLL_TIMEOUT), "/api/v1/dialogue/turns/" + id + "/speeches");
                if (linesResponse.tooLarge) {
                    refuseTooLarge("speeches");
                    break;
                }
                if (linesResponse.status != 200) {
                    continue;
                }
                const auto list = parseBoundedJson(linesResponse.body);
                if (!list.is_object() || !list.contains("turn") || !list.contains("speeches") ||
                    !list["speeches"].is_array() || list["speeches"].size() > 8 ||
                    !list.contains("generation_complete") || !list["generation_complete"].is_boolean()) {
                    continue;
                }
                const auto confirmed = readTurn(list["turn"], argSubmission, result.turnRevision);
                if (!confirmed || !confirmed->progressive) {
                    continue;
                }
                if (confirmed->roleNarration) {
                    auto roles = readProgressiveNarration(linesResponse.body, roleState ? &*roleState : nullptr);
                    if (!roles) { continue; }
                    roleState = std::move(roles);
                    *view = *confirmed;
                    if (!roleState->complete) { continue; }
                } else if (roleState) {
                    continue; // A role-aware turn cannot downgrade to untagged plain speech.
                }
                if (confirmed->status != "ready" || list["generation_complete"] != true || list["speeches"].empty()) { continue; }
                bool allSpoken = true;
                bool validReceipts = true;
                std::string failedReason;
                std::vector<std::string> ids;
                for (const auto& line : list["speeches"]) {
                    const auto* speechId = line.is_object() ? stringMember(line, "speech_id") : nullptr;
                    const auto receipt = line.is_object() ? line.find("delivery") : line.end();
                    if (!speechId || !validSpeechId(*speechId) || std::find(ids.begin(), ids.end(), *speechId) != ids.end() ||
                        receipt == line.end()) {
                        validReceipts = false;
                        break;
                    }
                    ids.push_back(*speechId);
                    if (receipt->is_null()) {
                        allSpoken = false;
                        continue;
                    }
                    if (!receipt->is_object()) {
                        validReceipts = false;
                        break;
                    }
                    const auto* deliveredId = stringMember(*receipt, "speech_id");
                    const auto* deliveredTurn = stringMember(*receipt, "turn_id");
                    const auto* deliveredStatus = stringMember(*receipt, "status");
                    if (!deliveredId || *deliveredId != *speechId || !deliveredTurn || *deliveredTurn != id ||
                        !deliveredStatus || (*deliveredStatus != "spoken" && *deliveredStatus != "not_spoken")) {
                        validReceipts = false;
                        break;
                    }
                    if (*deliveredStatus == "not_spoken") {
                        const auto* reason = stringMember(*receipt, "reason");
                        if (!reason || !validDeliveryReason(*reason)) {
                            validReceipts = false;
                            break;
                        }
                        allSpoken = false;
                        if (failedReason.empty()) {
                            failedReason = *reason;
                        }
                    }
                }
                // A correlated failed line is terminal; missing receipts remain pending and malformed lists confer no outcome.
                if (validReceipts && !failedReason.empty()) {
                    view->speechStatus = "not_spoken";
                    view->speechReason = failedReason;
                } else if (validReceipts && allSpoken) {
                    view->speechStatus = "spoken";
                }
            }
            if (argSubmission.narrator && !narratorAttempted && view->status == "ready" && view->presentation.empty()
                && !view->narratorText.empty() && !cancelled(id)) {
                narratorAttempted = true; // Never submit the text twice, even if the presentation receipt is lost.
                const TurnFences fences{id, ctx.instanceId, ctx.revision, result.turnRevision};
                const auto shown = memberNarratorPresenter ? memberNarratorPresenter->presentNarratorTurn(fences, *argSubmission.narrator,
                    view->narratorSpeaker, view->narratorText, turnDeadline, std::chrono::milliseconds(1000))
                    : PresentOutcome{false, false, "INTERNAL_ERROR"};
                if (!shown.unknown) {
                    json report = {{"game_instance_id", ctx.instanceId}, {"context_revision", ctx.revision},
                        {"turn_revision", result.turnRevision}, {"outcome", shown.presented ? "presented" : "not_presented"}};
                    if (!shown.presented) { report["reason"] = shown.reason; }
                    const auto body = dumpJson(report);
                    for (int attempt = 0; attempt < MAX_POSTS && !memberStopping; ++attempt) {
                        // The receipt echoes the whole turn; an oversized one ends the reports and the poll reads the stored turn.
                        const auto receipt = postTurnRequest(memberApiBase, std::chrono::milliseconds(1000),
                            "/api/v1/game/dialogue/turns/" + id + "/presentation", body);
                        if (receipt.tooLarge) {
                            memberLog.write("chat_presentation_response_too_large", fields + " limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES));
                            break;
                        }
                        if (receipt.status == 200) {
                            const auto doc = parseBoundedJson(receipt.body);
                            const auto echoed = doc.is_object() ? doc.find("turn") : doc.end();
                            if (echoed != doc.end()) {
                                const auto confirmed = readTurn(*echoed, argSubmission, result.turnRevision);
                                if (confirmed && confirmed->presentation == (shown.presented ? "presented" : "not_presented")
                                    && (shown.presented || confirmed->presentationReason == shown.reason)) {
                                    *view = *confirmed;break;
                                }
                            }
                        }
                        if (receipt.status != 0 && !transientStatus(receipt.status)) { break; }
                    }
                }
            }
            shorten(pollStart, *view);
            outcome = terminalOutcome(*view, detail);
        }

        if (cancelRequested(id) && outcome.empty()) {
            result.outcome = "cancelled";
            if (!memberStopping) {
                sendCancel(argSubmission);
            }
        } else if (responseTooLarge) {
            // The server may still hold the turn, so it is cancelled best-effort like a timeout.
            result.outcome = "failed";
            result.detail = "response_too_large";
            if (!memberStopping) {
                sendCancel(argSubmission);
            }
        } else if (outcome.empty()) {
            // Stopping, or the deadline passed with the turn still live.
            result.outcome = memberStopping ? "cancelled" : "timeout";
            if (!memberStopping) {
                sendCancel(argSubmission);
            }
        } else {
            result.outcome = outcome;
            result.detail = detail;
        }
        settle();
    }

    // Posts the cancellation of the original submission with bounded retries. It is
    // best-effort: every outcome is only logged, and a stop ends the retries.
    void ChatWorker::sendCancel(const ChatSubmission& argSubmission) {
        const auto& ctx = argSubmission.context;
        const auto  fields = "turn_id=" + argSubmission.turnId;
        const auto  serialized = dumpJson({
             { "turn_id", argSubmission.turnId },
             { "client_id", ctx.clientId },
             { "game_instance_id", ctx.instanceId },
             { "context_revision", ctx.revision },
             { "load_generation", ctx.loadGeneration },
        });
        const auto deadline = std::chrono::steady_clock::now() + CANCEL_BUDGET;
        for (int attempt = 1; attempt <= MAX_POSTS; ++attempt) {
            // The acknowledgement echoes the whole turn, so it is read with the turn limit.
            const auto response = postTurnRequest(memberApiBase, boundedTimeout(deadline, HTTP_MAX_TIMEOUT), CANCEL_PATH, serialized);
            const auto attemptField = " attempt=" + std::to_string(attempt);
            if (response.tooLarge) {
                // A definite refusal of the receipt, not a confirmation; the same bytes would bring back the same answer.
                memberLog.write("chat_cancel_response_too_large", fields + attemptField + " limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES));
                return;
            }
            if (response.status != 0 && !transientStatus(response.status)) {
                const auto doc = parseBoundedJson(response.body);
                if (response.status == 200) {
                    // Logged as cancelled only when the server confirms this exact turn.
                    const auto  confirmed = doc.is_object() ? doc.find("cancelled") : doc.end();
                    const auto  turn = doc.is_object() ? doc.find("turn") : doc.end();
                    const auto* turnId = turn != doc.end() && turn->is_object() ? stringMember(*turn, "turn_id") : nullptr;
                    const bool  ok = confirmed != doc.end() && confirmed->is_boolean() && confirmed->get<bool>() && turnId && *turnId == argSubmission.turnId;
                    const auto  previous = ok ? safeCode(stringMember(doc, "previous_status")) : std::string();
                    memberLog.write(ok ? "chat_cancel_posted" : "chat_cancel_unconfirmed",
                        fields + attemptField + " http_status=200" + (previous.empty() ? std::string() : " previous_status=" + previous));
                } else {
                    const auto code = doc.is_object() ? safeCode(stringMember(doc, "error")) : std::string();
                    memberLog.write("chat_cancel_refused", fields + attemptField + " http_status=" + std::to_string(response.status) + (code.empty() ? std::string() : " error=" + code));
                }
                return;
            }
            memberLog.write("chat_cancel_failed", fields + attemptField +
                                                 (response.status != 0 ? " http_status=" + std::to_string(response.status) : " error=" + httplib::to_string(response.error)));
            if (attempt == MAX_POSTS || deadline - std::chrono::steady_clock::now() < POST_BACKOFF + std::chrono::milliseconds(200)) {
                return;
            }
            if (waitStopping(POST_BACKOFF)) {
                return;
            }
        }
    }
}
