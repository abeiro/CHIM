// Builds the Prisma Settings request, checks the server's answer, writes the page's view
// and runs the single fetch worker (see PrismaSettings.h).

#include "features/settings/PrismaSettings.h"

#include "json_http.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <exception>

namespace chim {
    namespace {
        using json = nlohmann::json;

        constexpr std::uint64_t MAX_CONTEXT_REVISION = 9007199254740991ULL;
        constexpr std::size_t   MAX_PLUGIN_BYTES = 256;
        constexpr std::size_t   MAX_PRESET_LABEL_BYTES = 1024;
        constexpr std::size_t   MAX_LANGUAGE_BYTES = 35;
        constexpr double        MAX_SPEECH_NUMBER = 100.0;

        constexpr const char* DIALOGUE_SLOT_NAMES[] = { "standard", "fast", "powerful", "experimental" };
        constexpr const char* SOURCES[] = { "global", "profile", "character" };
        constexpr const char* CONNECTION_STATES[] = { "assigned", "unassigned", "unavailable" };
        constexpr const char* CONNECTION_REASONS[] = {
            "unassigned", "connection_missing", "connection_kind", "connection_disabled", "connection_invalid", "credential_binding",
        };
        constexpr const char* TASK_STATUSES[] = { "live", "planned" };
        constexpr const char* TASK_SELECTIONS[] = { "inherit", "override", "unassigned" };
        constexpr const char* NARRATION_MODES[] = { "off", "text_only", "character_voice", "default_narrator_voice" };
        constexpr const char* VOICE_STATES[] = {
            "assigned", "automatic", "speech_disabled", "speech_connection_unassigned", "speech_connection_unavailable",
            "engine_mismatch", "automatic_unavailable",
        };

        // True when argText is one of argAllowed.
        template <std::size_t N>
        bool isOneOf(const std::string& argText, const char* const (&argAllowed)[N]) {
            return std::any_of(std::begin(argAllowed), std::end(argAllowed), [&argText](const char* argName) { return argText == argName; });
        }

        // Upper-case hex of argValue with exactly argDigits digits.
        std::string upperHex(std::uint32_t argValue, int argDigits) {
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "%0*X", argDigits, argValue);
            return buffer;
        }

        // 32 lower-case hex characters, as game_instance_id and client_id.
        bool isHexId(const std::string& argText) {
            return argText.size() == 32 &&
                   std::all_of(argText.begin(), argText.end(), [](char argChar) { return (argChar >= '0' && argChar <= '9') || (argChar >= 'a' && argChar <= 'f'); });
        }

        // 1-256 printable ASCII characters ending in .esm, .esp or .esl (any case).
        bool isPluginName(const std::string& argName) {
            if (argName.empty() || argName.size() > MAX_PLUGIN_BYTES ||
                !std::all_of(argName.begin(), argName.end(), [](char argChar) { return argChar >= 0x20 && argChar <= 0x7E; })) {
                return false;
            }
            std::string suffix = argName.size() > 4 ? argName.substr(argName.size() - 4) : std::string();
            for (auto& c : suffix) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return suffix == ".esm" || suffix == ".esp" || suffix == ".esl";
        }

        // A registry key: 1-64 lower-case ASCII letters, digits or underscores.
        bool isKey(const std::string& argText) {
            return !argText.empty() && argText.size() <= SettingsMessages::MAX_KEY_BYTES &&
                   std::all_of(argText.begin(), argText.end(), [](char argChar) { return (argChar >= 'a' && argChar <= 'z') || (argChar >= '0' && argChar <= '9') || argChar == '_'; });
        }

        // No C0 control character or DEL. Display strings never need them, and refusing
        // them keeps the escaped page JSON within twice the byte caps.
        bool isPlain(const std::string& argText) {
            return std::none_of(argText.begin(), argText.end(), [](char argChar) { return (static_cast<unsigned char>(argChar) < 0x20) || argChar == 0x7F; });
        }

        // Number of Unicode code points in argText. The JSON parser has already rejected
        // invalid UTF-8, so every byte that is not a continuation byte starts one.
        std::size_t codePointCount(const std::string& argText) {
            return static_cast<std::size_t>(std::count_if(argText.begin(), argText.end(), [](char argChar) { return (static_cast<unsigned char>(argChar) & 0xC0) != 0x80; }));
        }

        // A non-negative JSON integer no larger than argMax.
        bool readCount(const json& argValue, std::uint64_t argMax, std::uint64_t& argOut) {
            if (argValue.is_number_unsigned()) {
                argOut = argValue.get<std::uint64_t>();
            } else if (argValue.is_number_integer() && argValue.get<std::int64_t>() >= 0) {
                argOut = static_cast<std::uint64_t>(argValue.get<std::int64_t>());
            } else {
                return false;
            }
            return argOut <= argMax;
        }

        // A plain string member no longer than argCap bytes; the parser already rejected invalid UTF-8.
        bool readText(const json& argObject, const char* argKey, std::size_t argCap, std::string& argOut) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end() || !it->is_string() || it->get_ref<const std::string&>().size() > argCap || !isPlain(it->get_ref<const std::string&>())) {
                return false;
            }
            argOut = it->get<std::string>();
            return true;
        }

        // A plain string-or-null member no longer than argCap bytes.
        bool readOptionalText(const json& argObject, const char* argKey, std::size_t argCap, std::optional<std::string>& argOut) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end()) {
                return false;
            }
            if (it->is_null()) {
                argOut.reset();
                return true;
            }
            std::string text;
            if (!readText(argObject, argKey, argCap, text)) {
                return false;
            }
            argOut = std::move(text);
            return true;
        }

        // A string member that is one of argAllowed.
        template <std::size_t N>
        bool readEnum(const json& argObject, const char* argKey, const char* const (&argAllowed)[N], std::string& argOut) {
            return readText(argObject, argKey, SettingsMessages::MAX_KEY_BYTES, argOut) && isOneOf(argOut, argAllowed);
        }

        // A finite number in [0, MAX_SPEECH_NUMBER] or null.
        bool readOptionalNumber(const json& argValue, std::optional<double>& argOut) {
            if (argValue.is_null()) {
                argOut.reset();
                return true;
            }
            if (!argValue.is_number()) {
                return false;
            }
            const double value = argValue.get<double>();
            if (!std::isfinite(value) || value < 0.0 || value > MAX_SPEECH_NUMBER) {
                return false;
            }
            argOut = value;
            return true;
        }

        // A CONNECTION object: state, label (at most 64 code points), model and reason.
        bool readConnection(const json& argValue, SettingsConnection& argOut) {
            if (!argValue.is_object() || !readEnum(argValue, "state", CONNECTION_STATES, argOut.state) ||
                !readOptionalText(argValue, "label", SettingsMessages::MAX_LABEL_BYTES, argOut.label) ||
                !readOptionalText(argValue, "model", SettingsMessages::MAX_MODEL_BYTES, argOut.model) ||
                !readOptionalText(argValue, "reason", SettingsMessages::MAX_KEY_BYTES, argOut.reason)) {
                return false;
            }
            if (argOut.label && codePointCount(*argOut.label) > SettingsMessages::MAX_LABEL_CODE_POINTS) {
                return false;
            }
            return !argOut.reason || isOneOf(*argOut.reason, CONNECTION_REASONS);
        }

        // A dialogue slot or role row: its key, source and connection.
        bool readAssignment(const json& argValue, const char* argKey, SettingsAssignment& argOut) {
            const auto connection = argValue.is_object() ? argValue.find("connection") : argValue.end();
            return argValue.is_object() && readText(argValue, argKey, SettingsMessages::MAX_KEY_BYTES, argOut.name) && isKey(argOut.name) &&
                   readEnum(argValue, "source", SOURCES, argOut.source) && connection != argValue.end() && readConnection(*connection, argOut.connection);
        }

        // One task row.
        bool readTask(const json& argValue, SettingsTask& argOut) {
            if (!argValue.is_object()) {
                return false;
            }
            const auto connection = argValue.find("connection");
            return readText(argValue, "task", SettingsMessages::MAX_KEY_BYTES, argOut.task) && isKey(argOut.task) &&
                   readText(argValue, "label", SettingsMessages::MAX_TASK_LABEL_BYTES, argOut.label) &&
                   readText(argValue, "category", SettingsMessages::MAX_KEY_BYTES, argOut.category) && isKey(argOut.category) &&
                   readEnum(argValue, "status", TASK_STATUSES, argOut.status) &&
                   readOptionalText(argValue, "note", SettingsMessages::MAX_NOTE_BYTES, argOut.note) &&
                   readEnum(argValue, "selection", TASK_SELECTIONS, argOut.selection) && readEnum(argValue, "source", SOURCES, argOut.source) &&
                   connection != argValue.end() && readConnection(*connection, argOut.connection);
        }

        // A {"value": ..., "source": ...} speech member; argReadValue reads the value.
        template <typename ReadValue>
        bool readSourced(const json& argSpeech, const char* argKey, std::string& argSource, ReadValue argReadValue) {
            const auto it = argSpeech.find(argKey);
            if (it == argSpeech.end() || !it->is_object() || !readEnum(*it, "source", SOURCES, argSource)) {
                return false;
            }
            const auto value = it->find("value");
            return value != it->end() && argReadValue(*value);
        }

        // The speech object of a resolved answer.
        bool readSpeech(const json& argSpeech, SettingsSpeech& argOut) {
            if (!argSpeech.is_object()) {
                return false;
            }
            const bool enabled = readSourced(argSpeech, "enabled", argOut.enabledSource, [&argOut](const json& argValue) {
                argOut.enabled = argValue.is_boolean() && argValue.get<bool>();
                return argValue.is_boolean();
            });
            const bool language = readSourced(argSpeech, "language", argOut.languageSource, [&argOut](const json& argValue) {
                if (argValue.is_null()) {
                    argOut.language.reset();
                    return true;
                }
                if (!argValue.is_string()) {
                    return false;
                }
                const auto& text = argValue.get_ref<const std::string&>();
                const bool  tag = !text.empty() && text.size() <= MAX_LANGUAGE_BYTES &&
                                 std::all_of(text.begin(), text.end(), [](char argChar) { return std::isalnum(static_cast<unsigned char>(argChar)) || argChar == '-' || argChar == '_'; });
                if (tag) {
                    argOut.language = text;
                }
                return tag;
            });
            const bool speed = readSourced(argSpeech, "speed", argOut.speedSource, [&argOut](const json& argValue) { return readOptionalNumber(argValue, argOut.speed); });
            const bool temperature =
                readSourced(argSpeech, "temperature", argOut.temperatureSource, [&argOut](const json& argValue) { return readOptionalNumber(argValue, argOut.temperature); });
            const auto connection = argSpeech.find("connection");
            if (!enabled || !language || !speed || !temperature || connection == argSpeech.end() || !connection->is_object() ||
                !readEnum(*connection, "source", SOURCES, argOut.connectionSource)) {
                return false;
            }
            const auto value = connection->find("connection");
            return value != connection->end() && readConnection(*value, argOut.connection) && readEnum(argSpeech, "voice_state", VOICE_STATES, argOut.voiceState);
        }

        // The target object: status none for a global request, unknown or known otherwise.
        bool readTarget(const SettingsRequest& argRequest, const json& argTarget, PrismaSettings& argOut) {
            if (!argTarget.is_object() || !readText(argTarget, "status", 16, argOut.targetStatus)) {
                return false;
            }
            if (argRequest.hasTarget ? (argOut.targetStatus != "unknown" && argOut.targetStatus != "known") : argOut.targetStatus != "none") {
                return false;
            }
            // The character ID is checked for shape only; it is never shown or kept.
            const auto    characterId = argTarget.find("character_id");
            std::uint64_t ignored = 0;
            if (characterId == argTarget.end() || (!characterId->is_null() && !readCount(*characterId, MAX_CONTEXT_REVISION, ignored))) {
                return false;
            }
            const auto preset = argTarget.find("preset");
            if (preset == argTarget.end()) {
                return false;
            }
            if (preset->is_null()) {
                return true;
            }
            const auto id = preset->is_object() ? preset->find("preset_id") : preset->end();
            if (!preset->is_object() || id == preset->end() || !readCount(*id, MAX_CONTEXT_REVISION, argOut.presetId) ||
                !readOptionalText(*preset, "label", MAX_PRESET_LABEL_BYTES, argOut.presetLabel) || !readText(*preset, "status", 16, argOut.presetStatus) ||
                (argOut.presetStatus != "active" && argOut.presetStatus != "archived")) {
                return false;
            }
            argOut.hasPreset = true;
            return true;
        }

        // The settings object and, when resolved, the four lists and speech.
        bool readBody(const json& argDoc, PrismaSettings& argOut) {
            const auto settings = argDoc.find("settings");
            if (settings == argDoc.end() || !settings->is_object() || !readText(*settings, "status", 32, argOut.settingsStatus) ||
                !readOptionalText(*settings, "scope", 16, argOut.settingsScope)) {
                return false;
            }
            const bool resolved = argOut.settingsStatus == "resolved";
            if ((!resolved && argOut.settingsStatus != "not_initialized" && argOut.settingsStatus != "invalid_state") ||
                (argOut.settingsScope && !isOneOf(*argOut.settingsScope, SOURCES))) {
                return false;
            }
            // The additive setting is optional for old servers. Invalid present data refuses the view, never guesses Off.
            const auto narration = argDoc.find("narration");
            if (narration != argDoc.end() && !narration->is_null()) {
                std::string mode;
                std::string source;
                if (!resolved || !narration->is_object() || narration->size() != 2 || !readEnum(*narration, "mode", NARRATION_MODES, mode) ||
                    !readText(*narration, "source", 16, source) || source != "global") {
                    return false;
                }
                argOut.narrationMode = std::move(mode);
            }
            // Validate the additive global capability even when character resolution failed.
            const auto edit = argDoc.find("narration_edit");
            if (edit != argDoc.end() && !edit->is_null()) {
                std::string mode;
                std::uint64_t revision = 0;
                if (!edit->is_object() || edit->size() != 2 || !edit->contains("global_revision") ||
                    !readCount((*edit)["global_revision"], MAX_CONTEXT_REVISION, revision) || revision == 0 || revision >= MAX_CONTEXT_REVISION ||
                    !readEnum(*edit, "mode", NARRATION_MODES, mode)) {
                    return false;
                }
                if (argOut.narrationMode && *argOut.narrationMode != mode) { return false; }
                argOut.narrationRevision = revision;
                argOut.narrationSavedMode = std::move(mode);
            }
            const auto slots = argDoc.find("dialogue_slots");
            const auto roles = argDoc.find("roles");
            const auto tasks = argDoc.find("tasks");
            const auto speech = argDoc.find("speech");
            if (slots == argDoc.end() || roles == argDoc.end() || tasks == argDoc.end() || speech == argDoc.end() || !slots->is_array() ||
                !roles->is_array() || !tasks->is_array()) {
                return false;
            }
            if (!resolved) {
                return slots->empty() && roles->empty() && tasks->empty() && speech->is_null();
            }
            if (slots->size() != SettingsMessages::DIALOGUE_SLOTS || roles->size() > SettingsMessages::MAX_ROLES || tasks->size() > SettingsMessages::MAX_TASKS) {
                return false;
            }
            for (std::size_t i = 0; i < slots->size(); ++i) {
                SettingsAssignment slot;
                if (!readAssignment((*slots)[i], "slot", slot) || slot.name != DIALOGUE_SLOT_NAMES[i]) {
                    return false;
                }
                argOut.dialogueSlots.push_back(std::move(slot));
            }
            for (const auto& item : *roles) {
                SettingsAssignment role;
                if (!readAssignment(item, "role", role)) {
                    return false;
                }
                argOut.roles.push_back(std::move(role));
            }
            for (const auto& item : *tasks) {
                SettingsTask task;
                if (!readTask(item, task)) {
                    return false;
                }
                argOut.tasks.push_back(std::move(task));
            }
            SettingsSpeech speechValues;
            if (!readSpeech(*speech, speechValues)) {
                return false;
            }
            argOut.speech = std::move(speechValues);
            return true;
        }

        // Builds a result with no settings.
        SettingsResult failure(const SettingsRequest& argRequest, NpcDetailsState argState, const char* argReason) {
            SettingsResult result;
            result.requestGeneration = argRequest.requestGeneration;
            result.state = argState;
            result.reason = argReason;
            return result;
        }

        // Maps a non-200 answer by its status and error code. A 404 or 405 means the server
        // predates this route.
        SettingsResult errorResult(const SettingsRequest& argRequest, int argStatus, const std::string& argBody) {
            std::string code;
            if (argBody.size() <= SettingsMessages::MAX_RESPONSE_BYTES) {
                const auto doc = parseBoundedJson(argBody);
                if (doc.is_object()) {
                    const auto it = doc.find("error");
                    if (it != doc.end() && it->is_string() && it->get_ref<const std::string&>().size() <= 64) {
                        code = it->get<std::string>();
                    }
                }
            }
            if (argStatus == 404 || argStatus == 405) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "route_missing");
            }
            if (argStatus == 409 && (code == "stale_context" || code == "no_context" || code == "context_not_ready")) {
                return failure(argRequest, NpcDetailsState::STALE, code == "stale_context" ? "stale_context" : (code == "no_context" ? "no_context" : "context_not_ready"));
            }
            if (argStatus == 403) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "refused");
            }
            if (argStatus == 400) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, (code == "identity_rejected" || code == "invalid_target") ? "identity_rejected" : "bad_request");
            }
            if (argStatus == 503) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "server_unavailable");
            }
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "http_error");
        }

        // The page's form of one connection; reason is kept so the page can explain it.
        json connectionJson(const SettingsConnection& argConnection) {
            return {
                { "state", argConnection.state },
                { "label", argConnection.label ? json(*argConnection.label) : json(nullptr) },
                { "model", argConnection.model ? json(*argConnection.model) : json(nullptr) },
                { "reason", argConnection.reason ? json(*argConnection.reason) : json(nullptr) },
            };
        }

        // The page's form of a slot or role list.
        json assignmentsJson(const std::vector<SettingsAssignment>& argRows) {
            json rows = json::array();
            for (const auto& row : argRows) {
                rows.push_back({ { "name", row.name }, { "source", row.source }, { "connection", connectionJson(row.connection) } });
            }
            return rows;
        }

        // Optional values as JSON null when absent.
        template <typename T>
        json optionalJson(const std::optional<T>& argValue) {
            return argValue ? json(*argValue) : json(nullptr);
        }
    }

    // Checks every field against the server's documented formats before writing the body.
    std::string SettingsMessages::requestBody(const SettingsRequest& argRequest) {
        if (argRequest.narrationWriteMode || argRequest.expectedGlobalRevision != 0 || !isHexId(argRequest.instanceId) || !isHexId(argRequest.clientId) || argRequest.contextRevision == 0 ||
            argRequest.contextRevision > MAX_CONTEXT_REVISION) {
            return {};
        }
        json target = nullptr;
        if (argRequest.hasTarget) {
            if ((argRequest.rid >> 24) == 0xFF || argRequest.provenance.localFormId > 0xFFFFFF || !isPluginName(argRequest.provenance.plugin)) {
                return {};
            }
            target = {
                { "rid", upperHex(argRequest.rid, 8) },
                { "plugin", argRequest.provenance.plugin },
                { "local_form_id", upperHex(argRequest.provenance.localFormId, 6) },
            };
        }
        return dumpJson({
            { "game_instance_id", argRequest.instanceId },
            { "client_id", argRequest.clientId },
            { "context_revision", argRequest.contextRevision },
            { "load_generation", argRequest.loadGeneration },
            { "target", target },
        });
    }

    // Reuse context validation without a target, then form the closed write body.
    std::string SettingsMessages::writeBody(const SettingsRequest& argRequest) {
        if (!argRequest.narrationWriteMode || argRequest.hasTarget || argRequest.expectedGlobalRevision == 0 ||
            argRequest.expectedGlobalRevision >= MAX_CONTEXT_REVISION ||
            (*argRequest.narrationWriteMode != "off" && *argRequest.narrationWriteMode != "text_only" &&
             *argRequest.narrationWriteMode != "character_voice")) {
            return {};
        }
        auto read = argRequest;
        read.narrationWriteMode.reset();
        read.expectedGlobalRevision = 0;
        const auto body = requestBody(read);
        if (body.empty()) { return {}; }
        auto doc = parseBoundedJson(body);
        doc.erase("target");
        doc["expected_global_revision"] = argRequest.expectedGlobalRevision;
        doc["mode"] = *argRequest.narrationWriteMode;
        return dumpJson(doc);
    }

    // Only a strict acknowledgement advances native revision; all other outcomes require Refresh.
    SettingsResult SettingsMessages::readWriteResponse(const SettingsRequest& argRequest, const NpcHttpResponse& argResponse) {
        auto result = failure(argRequest, NpcDetailsState::UNAVAILABLE, "refresh_required");
        if (writeBody(argRequest).empty() || !argResponse.reached || argResponse.status != 200 ||
            argResponse.body.size() > MAX_WRITE_RESPONSE_BYTES) { return result; }
        const auto doc = parseBoundedJson(argResponse.body);
        if (!doc.is_object() || doc.size() != 5 || doc.value("schema", json()) != "chim.inline_narration_setting/1" ||
            doc.value("scope", json()) != "global" || doc.value("mode", json()) != *argRequest.narrationWriteMode ||
            !doc.contains("context") || !doc["context"].is_object() || doc["context"].size() != 4 ||
            !doc.contains("global_revision")) { return result; }
        const auto& context = doc["context"];
        std::uint64_t revision = 0, contextRevision = 0, load = 0;
        if (context.value("game_instance_id", json()) != argRequest.instanceId || context.value("client_id", json()) != argRequest.clientId ||
            !context.contains("context_revision") || !context.contains("load_generation") ||
            !readCount(context["context_revision"], MAX_CONTEXT_REVISION, contextRevision) || contextRevision != argRequest.contextRevision ||
            !readCount(context["load_generation"], 0xFFFFFFFFULL, load) || load != argRequest.loadGeneration ||
            !readCount(doc["global_revision"], MAX_CONTEXT_REVISION, revision) || revision <= argRequest.expectedGlobalRevision) { return result; }
        result.state = NpcDetailsState::READY;
        result.reason.clear();
        result.savedMode = argRequest.narrationWriteMode;
        result.globalRevision = revision;
        return result;
    }

    // Unreachable server: OFFLINE. Non-200: by status and code. 200: schema, echoed
    // context, a target status that fits the request and every field within its enum and
    // cap, or UNAVAILABLE. An echo of another context is STALE.
    SettingsResult SettingsMessages::readResponse(const SettingsRequest& argRequest, const NpcHttpResponse& argResponse) {
        if (!argResponse.reached) {
            return failure(argRequest, NpcDetailsState::OFFLINE, "unreachable");
        }
        if (argResponse.status != 200) {
            return errorResult(argRequest, argResponse.status, argResponse.body);
        }
        if (argResponse.body.size() > MAX_RESPONSE_BYTES) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        const auto doc = parseBoundedJson(argResponse.body);
        const auto schema = doc.is_object() ? doc.find("schema") : doc.end();
        if (!doc.is_object() || schema == doc.end() || !schema->is_string() || schema->get_ref<const std::string&>() != SCHEMA) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }

        const auto context = doc.find("context");
        if (context == doc.end() || !context->is_object()) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        std::string   instanceId;
        std::string   clientId;
        std::uint64_t contextRevision = 0;
        std::uint64_t loadGeneration = 0;
        const auto    revision = context->find("context_revision");
        const auto    load = context->find("load_generation");
        if (!readText(*context, "game_instance_id", 32, instanceId) || !readText(*context, "client_id", 32, clientId) || revision == context->end() ||
            load == context->end() || !readCount(*revision, MAX_CONTEXT_REVISION, contextRevision) || !readCount(*load, 0xFFFFFFFFULL, loadGeneration)) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        if (instanceId != argRequest.instanceId || clientId != argRequest.clientId || contextRevision != argRequest.contextRevision ||
            loadGeneration != argRequest.loadGeneration) {
            return failure(argRequest, NpcDetailsState::STALE, "context_mismatch");
        }

        PrismaSettings settings;
        const auto     target = doc.find("target");
        if (target == doc.end() || !readTarget(argRequest, *target, settings) || !readBody(doc, settings)) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        SettingsResult result;
        result.requestGeneration = argRequest.requestGeneration;
        result.state = NpcDetailsState::READY;
        result.settings = std::move(settings);
        return result;
    }

    // The Settings part of a menu snapshot. settings is present only when ready. Every
    // string was checked for plain text and its cap, so the escaped form stays within
    // twice the caps (39519 bytes measured with every list and string at its limit).
    json settingsPageJson(const SettingsPageView& argView) {
        json view = {
            { "state", NpcDetailsMessages::stateName(argView.state) },
            { "reason", argView.reason },
            { "request", argView.request },
            { "scope", argView.npcScope ? "npc" : "global" },
            { "settings", nullptr },
            { "narrationSave", argView.narrationSaveState },
            { "narrationSaveRequest", argView.narrationSaveRequest },
        };
        if (argView.state != NpcDetailsState::READY || !argView.settings) {
            return view;
        }
        const auto& s = *argView.settings;
        json        preset = nullptr;
        if (s.hasPreset) {
            preset = { { "id", s.presetId }, { "label", optionalJson(s.presetLabel) }, { "status", s.presetStatus } };
        }
        json tasks = json::array();
        for (const auto& task : s.tasks) {
            tasks.push_back({
                { "task", task.task },
                { "label", task.label },
                { "category", task.category },
                { "status", task.status },
                { "note", optionalJson(task.note) },
                { "selection", task.selection },
                { "source", task.source },
                { "connection", connectionJson(task.connection) },
            });
        }
        json speech = nullptr;
        if (s.speech) {
            const auto& sp = *s.speech;
            speech = {
                { "enabled", { { "value", sp.enabled }, { "source", sp.enabledSource } } },
                { "connection", { { "source", sp.connectionSource }, { "connection", connectionJson(sp.connection) } } },
                { "language", { { "value", optionalJson(sp.language) }, { "source", sp.languageSource } } },
                { "speed", { { "value", optionalJson(sp.speed) }, { "source", sp.speedSource } } },
                { "temperature", { { "value", optionalJson(sp.temperature) }, { "source", sp.temperatureSource } } },
                { "voiceState", sp.voiceState },
            };
        }
        view["settings"] = {
            { "target", s.targetStatus },
            { "preset", preset },
            { "status", s.settingsStatus },
            { "scope", optionalJson(s.settingsScope) },
            { "dialogueSlots", assignmentsJson(s.dialogueSlots) },
            { "roles", assignmentsJson(s.roles) },
            { "tasks", tasks },
            { "speech", speech },
            { "narration", s.narrationMode ? json{ { "mode", *s.narrationMode }, { "source", "global" } } : json(nullptr) },
            { "narrationEdit", s.narrationRevision && s.narrationSavedMode ? json{ { "mode", *s.narrationSavedMode } } : json(nullptr) },
            { "nativeSpeechMode", s.progressiveVoice ? json(*s.progressiveVoice ? "segments_v1" : "single") : json(nullptr) },
        };
        return view;
    }

    // Keeps the API base; start() launches the thread.
    SettingsWorker::SettingsWorker(std::string argApiBase, Log& argLog, std::function<void()> argNotify, std::optional<bool> argProgressiveVoice, bool argNarrationWrite) :
        memberApiBase(std::move(argApiBase)), memberLog(argLog), memberNotify(std::move(argNotify)), memberProgressiveVoice(argProgressiveVoice), memberNarrationWrite(argNarrationWrite) {
        memberFetch = [this](const std::string& argBody) { return httpFetch(argBody); };
    }

    // Keeps the replacement exchange; start() launches the thread.
    SettingsWorker::SettingsWorker(Fetch argFetch, Log& argLog, std::function<void()> argNotify, std::optional<bool> argProgressiveVoice, bool argNarrationWrite) :
        memberFetch(std::move(argFetch)), memberLog(argLog), memberNotify(std::move(argNotify)), memberProgressiveVoice(argProgressiveVoice), memberNarrationWrite(argNarrationWrite) {}

    // The thread uses this object, so it is joined first.
    SettingsWorker::~SettingsWorker() {
        stop();
    }

    // A thread that cannot be created leaves the worker off; submit() then refuses.
    bool SettingsWorker::start() {
        std::lock_guard lock(memberMutex);
        if (memberRunning || memberStopping) {
            return memberRunning;
        }
        try {
            // The thread entry catches any exception escaping run(), so it never ends the
            // game process; the aborted worker closes submit() and settles its newest request.
            memberThread = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    memberLog.writeFailure("settings_worker_aborted", {}, {}, std::current_exception());
                    abandonAfterAbort();
                }
            });
        } catch (...) {
            memberLog.write("settings_disabled", "reason=worker_start_failed");
            return false;
        }
        memberRunning = true;
        return true;
    }

    // Wakes the thread and joins it; the exchange in flight is bounded by REQUEST_TIMEOUT.
    void SettingsWorker::stop() {
        {
            std::lock_guard lock(memberMutex);
            memberStopping = true;
            memberRunning = false;
            memberWaiting.reset();
        }
        memberCv.notify_all();
        if (memberThread.joinable() && memberThread.get_id() != std::this_thread::get_id()) {
            memberThread.join();
        }
    }

    // A malformed request is refused here, so the page never waits for a result that cannot come.
    bool SettingsWorker::submit(const SettingsRequest& argRequest) {
        if ((memberNarrationWrite ? SettingsMessages::writeBody(argRequest) : SettingsMessages::requestBody(argRequest)).empty()) {
            return false;
        }
        {
            std::lock_guard lock(memberMutex);
            if (!memberRunning || memberStopping) {
                return false;
            }
            memberWaiting = argRequest;
            if (memberResult && memberResult->requestGeneration < argRequest.requestGeneration) {
                memberResult.reset();
            }
        }
        memberCv.notify_one();
        return true;
    }

    // Raises the cut-off; the worker checks it again before keeping a result.
    void SettingsWorker::cancel(std::uint64_t argGeneration) {
        std::lock_guard lock(memberMutex);
        memberCancelledUpTo = (std::max)(memberCancelledUpTo, argGeneration);
        if (memberWaiting && memberWaiting->requestGeneration <= memberCancelledUpTo) {
            memberWaiting.reset();
        }
        if (memberResult && memberResult->requestGeneration <= memberCancelledUpTo) {
            memberResult.reset();
        }
    }

    // The slot holds at most one result.
    std::optional<SettingsResult> SettingsWorker::takeResult() {
        std::lock_guard lock(memberMutex);
        auto            result = std::move(memberResult);
        memberResult.reset();
        return result;
    }

    // One request at a time, as NpcDetailsWorker::run(): a result is kept only when its
    // request was not cancelled or replaced meanwhile, then the owner is notified outside
    // the lock. Building the body, the exchange and reading the answer share one catch-all
    // that ends as client_error; a mutex or condition variable failure escapes to the
    // thread entry, which calls abandonAfterAbort with the generation in flight recorded.
    void SettingsWorker::run() {
        for (;;) {
            std::optional<SettingsRequest> request;
            {
                std::unique_lock lock(memberMutex);
                memberCv.wait(lock, [this]() { return memberStopping || memberWaiting.has_value(); });
                if (memberStopping) {
                    return;
                }
                request = std::move(memberWaiting);
                memberWaiting.reset();
                memberActiveGeneration = request->requestGeneration;
            }
            const std::uint64_t generation = request->requestGeneration;
            char                generationText[24];
            std::snprintf(generationText, sizeof(generationText), "%llu", static_cast<unsigned long long>(generation));

            SettingsResult result;
            try {
                if (memberNarrationWrite) {
                    result = SettingsMessages::readWriteResponse(*request, memberFetch(SettingsMessages::writeBody(*request)));
                } else {
                    result = SettingsMessages::readResponse(*request, memberFetch(SettingsMessages::requestBody(*request)));
                }
                if (result.settings) {
                    result.settings->progressiveVoice = memberProgressiveVoice;
                }
            } catch (...) {
                memberLog.writeFailure("settings_failed", "request_generation=", generationText, std::current_exception());
                result = failure(*request, NpcDetailsState::UNAVAILABLE, "client_error");
            }
            try {
                memberLog.write("settings_result", std::string("request_generation=") + generationText + " state=" + NpcDetailsMessages::stateName(result.state) +
                                                       " reason=" + result.reason);
            } catch (...) {
                // The line could not be built; the result below is still kept.
            }
            bool keep = false;
            {
                std::lock_guard lock(memberMutex);
                memberActiveGeneration.reset();
                const bool newerWaiting = memberWaiting && memberWaiting->requestGeneration > generation;
                keep = !memberStopping && !newerWaiting && generation > memberCancelledUpTo;
                if (keep) {
                    memberResult = std::move(result);
                }
            }
            if (keep) {
                notifyOwner(generationText);
            }
        }
    }

    // Recovery after the worker loop ended with an exception, as
    // NpcDetailsWorker::abandonAfterAbort(): the worker is marked stopped, the waiting and
    // in-flight records are dropped and the newest uncancelled one ends as UNAVAILABLE
    // client_error, unless stop() already ran. The same best-effort limits apply.
    void SettingsWorker::abandonAfterAbort() noexcept {
        const char* stage = "take";
        try {
            bool          deliver = false;
            std::uint64_t newest = 0;
            {
                std::lock_guard lock(memberMutex);
                const bool stopped = memberStopping;
                memberStopping = true;
                memberRunning = false;
                bool pending = false;
                if (memberActiveGeneration) {
                    newest = *memberActiveGeneration;
                    pending = true;
                }
                if (memberWaiting && (!pending || memberWaiting->requestGeneration > newest)) {
                    newest = memberWaiting->requestGeneration;
                    pending = true;
                }
                memberWaiting.reset();
                memberActiveGeneration.reset();
                stage = "settle";
                if (pending && !stopped && newest > memberCancelledUpTo) {
                    SettingsResult result;
                    result.requestGeneration = newest;
                    result.state = NpcDetailsState::UNAVAILABLE;
                    result.reason = "client_error";
                    memberResult = std::move(result);
                    deliver = true;
                }
            }
            char generationText[24];
            std::snprintf(generationText, sizeof(generationText), "%llu", static_cast<unsigned long long>(newest));
            try {
                memberLog.write("settings_recovered", std::string("request_generation=") + generationText + (deliver ? " outcome=client_error" : " outcome=none"));
            } catch (...) {
                // The line could not be built; the result is still delivered.
            }
            if (deliver) {
                notifyOwner(generationText);
            }
        } catch (...) {
            memberLog.writeFailure("settings_recovery_error", "stage=", stage, std::current_exception());
        }
    }

    // The notifier only queues game-thread work; if it throws anyway, the failure is
    // logged and the result stays in the slot until the owner next calls takeResult().
    void SettingsWorker::notifyOwner(const char* argGeneration) noexcept {
        if (!memberNotify) {
            return;
        }
        try {
            memberNotify();
        } catch (...) {
            memberLog.writeFailure("settings_notify_failed", "request_generation=", argGeneration, std::current_exception());
        }
    }

    // POST through the shared bounded client with the response cap raised to the route's
    // 64 KiB; no Origin header is sent and no proxy is configured.
    NpcHttpResponse SettingsWorker::httpFetch(const std::string& argBody) const {
        NpcHttpResponse out;
        auto            client = makeApiClient(memberApiBase, REQUEST_TIMEOUT);
        client.set_payload_max_length(memberNarrationWrite ? SettingsMessages::MAX_WRITE_RESPONSE_BYTES : SettingsMessages::MAX_RESPONSE_BYTES);
        // Exactly one PATCH; a lost response may hide a committed save and must never be replayed.
        const auto response = memberNarrationWrite ? client.Patch(SettingsMessages::WRITE_ROUTE, argBody, "application/json") :
                                                    client.Post(SettingsMessages::ROUTE, argBody, "application/json");
        if (!response) {
            out.error = httplib::to_string(response.error());
            return out;
        }
        out.reached = true;
        out.status = response->status;
        out.body = response->body;
        return out;
    }
}
