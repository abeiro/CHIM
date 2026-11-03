// NPC Details and current-load activation messages, checked page snapshots and
// the bounded worker implementation reused by independent route instances and the unknown-outcome
// Custom save record (see NpcDetails.h).

#include "features/npc/NpcDetails.h"

#include "json_http.h"
#include "voice.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <exception>

namespace chim {
    namespace {
        using json = nlohmann::json;

        constexpr std::uint64_t MAX_CONTEXT_REVISION = 9007199254740991ULL;
        constexpr std::size_t   MAX_PLUGIN_BYTES = 256;
        constexpr std::size_t   MAX_NAME_BYTES = 1024;
        constexpr std::size_t   MAX_GOAL_ID_BYTES = 128;
        constexpr std::size_t   MAX_GOAL_TEXT_BYTES = 512;
        constexpr std::size_t   MAX_LABEL_BYTES = 1024;
        constexpr std::size_t   MAX_VOICE_FIELD_BYTES = 256;
        constexpr std::size_t   MAX_TRUNCATED_PATHS = 64;
        constexpr std::size_t   MAX_PATH_BYTES = 64;
        constexpr std::size_t   MAX_TARGET_NAME_BYTES = 256;

        // The saved roleplay fields in the server's order, with their byte caps.
        struct ProfileField {
            const char* key;
            std::size_t cap;
            std::string NpcDetails::*member;
        };
        constexpr ProfileField PROFILE_FIELDS[] = {
            { "short_description", 3072, &NpcDetails::shortDescription },
            { "occupation", 4096, &NpcDetails::occupation },
            { "race", 512, &NpcDetails::race },
            { "gender", 512, &NpcDetails::gender },
            { "appearance", 4096, &NpcDetails::appearance },
            { "personality", 10240, &NpcDetails::personality },
            { "speech_style", 4096, &NpcDetails::speechStyle },
            { "background", 10240, &NpcDetails::background },
            { "custom", 10240, &NpcDetails::custom },
        };

        constexpr const char* VOICE_STATES[] = {
            "assigned", "automatic", "speech_disabled", "speech_connection_unassigned", "speech_connection_unavailable",
            "engine_mismatch", "automatic_unavailable", "settings_unavailable",
        };

        // Upper-case hex of argValue with exactly argDigits digits.
        std::string upperHex(std::uint32_t argValue, int argDigits) {
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "%0*X", argDigits, argValue);
            return buffer;
        }

        // ASCII lower-case copy; plugin names are compared this way.
        std::string asciiLower(std::string argText) {
            for (auto& c : argText) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return argText;
        }

        // 32 lower-case hex characters, as game_instance_id and client_id.
        bool isHexId(const std::string& argText) {
            if (argText.size() != 32) {
                return false;
            }
            for (const char c : argText) {
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
                    return false;
                }
            }
            return true;
        }

        // 1-256 printable ASCII characters ending in .esm, .esp or .esl (any case).
        bool isPluginName(const std::string& argName) {
            if (argName.empty() || argName.size() > MAX_PLUGIN_BYTES) {
                return false;
            }
            for (const char c : argName) {
                if (c < 0x20 || c > 0x7E) {
                    return false;
                }
            }
            const auto lower = asciiLower(argName);
            const auto suffix = lower.size() > 4 ? lower.substr(lower.size() - 4) : std::string();
            return suffix == ".esm" || suffix == ".esp" || suffix == ".esl";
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

        // A string member no longer than argCap bytes; the parser already rejected invalid UTF-8.
        bool readText(const json& argObject, const char* argKey, std::size_t argCap, std::string& argOut) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end() || !it->is_string() || it->get_ref<const std::string&>().size() > argCap) {
                return false;
            }
            argOut = it->get<std::string>();
            return true;
        }

        // A string-or-null member no longer than argCap bytes.
        bool readOptionalText(const json& argObject, const char* argKey, std::size_t argCap, std::optional<std::string>& argOut) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end()) {
                return false;
            }
            if (it->is_null()) {
                argOut.reset();
                return true;
            }
            if (!it->is_string() || it->get_ref<const std::string&>().size() > argCap) {
                return false;
            }
            argOut = it->get<std::string>();
            return true;
        }

        // Builds a result with no details.
        NpcDetailsResult failure(const NpcDetailsRequest& argRequest, NpcDetailsState argState, const char* argReason) {
            NpcDetailsResult result;
            result.requestGeneration = argRequest.requestGeneration;
            result.state = argState;
            result.reason = argReason;
            return result;
        }

        // Maps a non-200 answer by its status and error code. A 404 or 405 without the
        // details error codes means the server predates this route.
        NpcDetailsResult errorResult(const NpcDetailsRequest& argRequest, int argStatus, const std::string& argBody) {
            std::string code;
            if (argBody.size() <= NpcDetailsMessages::MAX_RESPONSE_BYTES) {
                const auto doc = parseBoundedJson(argBody);
                if (doc.is_object()) {
                    const auto it = doc.find("error");
                    if (it != doc.end() && it->is_string() && it->get_ref<const std::string&>().size() <= 64) {
                        code = it->get<std::string>();
                    }
                }
            }
            if (argStatus == 404 && code == "character_not_found") {
                return failure(argRequest, NpcDetailsState::UNKNOWN, "character_not_found");
            }
            if (argRequest.customEdit && argStatus == 404 && code == "profile_not_found") {
                return failure(argRequest, NpcDetailsState::UNKNOWN, "profile_not_found");
            }
            if (argRequest.customEdit && argStatus == 409 && code == "revision_conflict") {
                return failure(argRequest, NpcDetailsState::STALE, "revision_conflict");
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
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, code == "identity_rejected" ? "identity_rejected" : "bad_request");
            }
            if (argStatus == 503) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "server_unavailable");
            }
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "http_error");
        }

        // Reads the profile object into argOut; false on any missing, mistyped or oversized field.
        bool readProfile(const json& argProfile, NpcDetails& argOut) {
            if (!argProfile.is_object()) {
                return false;
            }
            const auto revision = argProfile.find("revision");
            if (revision == argProfile.end() || !readCount(*revision, MAX_CONTEXT_REVISION, argOut.profileRevision)) {
                return false;
            }
            for (const auto& field : PROFILE_FIELDS) {
                if (!readText(argProfile, field.key, field.cap, argOut.*field.member)) {
                    return false;
                }
            }
            const auto goals = argProfile.find("goals");
            if (goals == argProfile.end() || !goals->is_array() || goals->size() > NpcDetailsMessages::MAX_GOALS) {
                return false;
            }
            for (const auto& item : *goals) {
                NpcGoal goal;
                if (!item.is_object() || !readText(item, "id", MAX_GOAL_ID_BYTES, goal.id) || !readText(item, "text", MAX_GOAL_TEXT_BYTES, goal.text) ||
                    !readText(item, "status", 16, goal.status)) {
                    return false;
                }
                if (goal.status != "active" && goal.status != "completed" && goal.status != "abandoned") {
                    return false;
                }
                argOut.goals.push_back(std::move(goal));
            }
            return true;
        }

        // Reads preset (null or an object), voice and truncated into argOut.
        bool readSettings(const json& argDoc, NpcDetails& argOut) {
            const auto preset = argDoc.find("preset");
            if (preset == argDoc.end()) {
                return false;
            }
            if (!preset->is_null()) {
                const auto id = preset->is_object() ? preset->find("preset_id") : preset->end();
                if (!preset->is_object() || id == preset->end() || !readCount(*id, MAX_CONTEXT_REVISION, argOut.presetId) ||
                    !readOptionalText(*preset, "label", MAX_LABEL_BYTES, argOut.presetLabel) || !readText(*preset, "status", 16, argOut.presetStatus) ||
                    (argOut.presetStatus != "active" && argOut.presetStatus != "archived")) {
                    return false;
                }
                argOut.hasPreset = true;
            }
            const auto voice = argDoc.find("voice");
            if (voice == argDoc.end() || !voice->is_object() || !readText(*voice, "state", 64, argOut.voiceState) ||
                !readOptionalText(*voice, "engine", MAX_VOICE_FIELD_BYTES, argOut.voiceEngine) ||
                !readOptionalText(*voice, "voice_id", MAX_VOICE_FIELD_BYTES, argOut.voiceId)) {
                return false;
            }
            bool knownVoice = false;
            for (const char* state : VOICE_STATES) {
                knownVoice = knownVoice || argOut.voiceState == state;
            }
            if (!knownVoice) {
                return false;
            }
            const auto truncated = argDoc.find("truncated");
            if (truncated == argDoc.end() || !truncated->is_array() || truncated->size() > MAX_TRUNCATED_PATHS) {
                return false;
            }
            for (const auto& path : *truncated) {
                if (!path.is_string() || path.get_ref<const std::string&>().size() > MAX_PATH_BYTES) {
                    return false;
                }
                argOut.truncated.push_back(path.get<std::string>());
            }
            return true;
        }

        // The discover request with lower-cased plugin names, or null when the actors are not
        // 1 to 32 objects with a string plugin. Built the same way for the body and its acknowledgement.
        json discoverRequest(const NpcDiscovery& argDiscovery) {
            auto actors = parseBoundedJson(argDiscovery.actors);
            if (!actors.is_array() || actors.empty() || actors.size() > 32) {
                return nullptr;
            }
            for (auto& actor : actors) {
                if (!actor.is_object() || !actor.contains("plugin") || !actor["plugin"].is_string()) {
                    return nullptr;
                }
                actor["plugin"] = asciiLower(actor["plugin"].get<std::string>());
            }
            return {{"request_id", argDiscovery.requestId}, {"game_instance_id", argDiscovery.instanceId},
                {"client_id", argDiscovery.clientId}, {"context_revision", argDiscovery.contextRevision}, {"load_generation", argDiscovery.loadGeneration},
                {"operation", "discover"}, {"actors", actors}};
        }
    }

    // Strict serialization validates UTF-8 before counting its leading bytes; no replacement or trimming.
    bool NpcDetailsMessages::validCustomText(const std::string& argText) {
        if (argText.size() > 16000 || argText.find('\0') != std::string::npos) { return false; }
        try { (void) json(argText).dump(); } catch (const json::exception&) { return false; }
        std::size_t count = 0;
        for (const unsigned char byte : argText) { if ((byte & 0xC0) != 0x80) { ++count; } }
        return count <= 4000;
    }

    // Checks every field against the server's documented formats before writing the body.
    std::string NpcDetailsMessages::requestBody(const NpcDetailsRequest& argRequest) {
        const auto& plugin = argRequest.provenance.plugin;
        if (!isHexId(argRequest.instanceId) || !isHexId(argRequest.clientId) || argRequest.contextRevision == 0 ||
            argRequest.contextRevision > MAX_CONTEXT_REVISION || (argRequest.rid >> 24) == 0xFF || argRequest.provenance.localFormId > 0xFFFFFF ||
            !isPluginName(plugin)) {
            return {};
        }
        if (argRequest.customEdit) {
            if (argRequest.activation || argRequest.characterId == 0 || argRequest.characterId > MAX_CONTEXT_REVISION
                || argRequest.expectedRevision == 0 || argRequest.expectedRevision >= MAX_CONTEXT_REVISION
                || argRequest.rid == 0 || argRequest.rid == 0x14
                || argRequest.provenance.localFormId != (argRequest.rid & ((argRequest.rid >> 24) == 0xFE ? 0xFFF : 0xFFFFFF))
                || !validCustomText(argRequest.custom)) { return {}; }
            return dumpJson({{"game_instance_id", argRequest.instanceId}, {"client_id", argRequest.clientId},
                {"context_revision", argRequest.contextRevision}, {"load_generation", argRequest.loadGeneration},
                {"target", {{"rid", upperHex(argRequest.rid, 8)}, {"plugin", plugin}, {"local_form_id", upperHex(argRequest.provenance.localFormId, 6)}}},
                {"character_id", argRequest.characterId}, {"revision", argRequest.expectedRevision}, {"custom", argRequest.custom}});
        }
        if (argRequest.activation) {
            if (!validRequestId(argRequest.activationRequestId) || argRequest.expectedRevision > MAX_CONTEXT_REVISION
                || argRequest.rid == 0 || argRequest.rid == 0x14
                || argRequest.provenance.localFormId != (argRequest.rid & ((argRequest.rid >> 24) == 0xFE ? 0xFFF : 0xFFFFFF))
                || (argRequest.preference && *argRequest.preference != "automatic" && *argRequest.preference != "always_enabled" && *argRequest.preference != "excluded")) {
                return {};
            }
            json actor = {{"rid", upperHex(argRequest.rid, 8)}, {"plugin", plugin}, {"local_form_id", upperHex(argRequest.provenance.localFormId, 6)}};
            if (argRequest.preference) {
                actor["preference"] = *argRequest.preference;
                actor["expected_revision"] = argRequest.expectedRevision;
            }
            return dumpJson({{"game_instance_id", argRequest.instanceId}, {"client_id", argRequest.clientId},
                {"context_revision", argRequest.contextRevision}, {"load_generation", argRequest.loadGeneration},
                {"request_id", argRequest.activationRequestId}, {"operation", argRequest.preference ? "preference" : "status"},
                {"actors", json::array({actor})}});
        }
        return dumpJson({
            { "game_instance_id", argRequest.instanceId },
            { "client_id", argRequest.clientId },
            { "context_revision", argRequest.contextRevision },
            { "load_generation", argRequest.loadGeneration },
            { "target",
              {
                  { "rid", upperHex(argRequest.rid, 8) },
                  { "plugin", plugin },
                  { "local_form_id", upperHex(argRequest.provenance.localFormId, 6) },
              } },
        });
    }

    // Unreachable server: OFFLINE. Non-200: by status and code. 200: schema, echoed
    // context, the same reference and every field within its cap, or UNAVAILABLE. An echo
    // of another context is STALE; a different reference is an identity mismatch.
    NpcDetailsResult NpcDetailsMessages::readResponse(const NpcDetailsRequest& argRequest, const NpcHttpResponse& argResponse) {
        if (!argResponse.reached) {
            return failure(argRequest, NpcDetailsState::OFFLINE, "unreachable");
        }
        if (argResponse.status != 200) {
            if (argRequest.activation && argResponse.status == 409) {
                return failure(argRequest, NpcDetailsState::STALE, "refresh_required");
            }
            return errorResult(argRequest, argResponse.status, argResponse.body);
        }
        if (argResponse.body.size() > MAX_RESPONSE_BYTES) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        const auto doc = parseBoundedJson(argResponse.body);
        if (argRequest.activation) {
            std::string instanceId, clientId, requestId;
            std::uint64_t revision = 0, load = 0;
            if (!doc.is_object() || !readText(doc, "game_instance_id", 32, instanceId) || !readText(doc, "client_id", 32, clientId)
                || !readText(doc, "request_id", 64, requestId) || !doc.contains("context_revision") || !doc.contains("load_generation")
                || !readCount(doc["context_revision"], MAX_CONTEXT_REVISION, revision) || !readCount(doc["load_generation"], 0xFFFFFFFFULL, load)) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
            }
            if (instanceId != argRequest.instanceId || clientId != argRequest.clientId || revision != argRequest.contextRevision || load != argRequest.loadGeneration
                || requestId != argRequest.activationRequestId) {
                return failure(argRequest, NpcDetailsState::STALE, "context_mismatch");
            }
            if (!doc.contains("actors") || !doc["actors"].is_array() || doc["actors"].size() != 1
                || (!argRequest.preference && (!doc.contains("read_only") || doc["read_only"] != true))
                || (argRequest.preference && (!doc.contains("duplicate") || !doc["duplicate"].is_boolean()))) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
            }
            const auto& actor = doc["actors"][0];
            std::string rid, plugin, local;
            NpcActivation activation;
            if (!actor.is_object() || !readText(actor, "rid", 8, rid) || !readText(actor, "plugin", MAX_PLUGIN_BYTES, plugin)
                || !readText(actor, "local_form_id", 6, local) || !readText(actor, "preference", 16, activation.preference)
                || !actor.contains("revision") || !readCount(actor["revision"], MAX_CONTEXT_REVISION, activation.revision)
                || !actor.contains("approved") || !actor["approved"].is_boolean() || !readText(actor, "reason", 32, activation.reason)) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
            }
            if (rid != upperHex(argRequest.rid, 8) || asciiLower(plugin) != asciiLower(argRequest.provenance.plugin)
                || local != upperHex(argRequest.provenance.localFormId, 6)) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "identity_mismatch");
            }
            activation.approved = actor["approved"].get<bool>();
            const bool excluded = activation.preference == "excluded";
            if ((activation.preference != "automatic" && activation.preference != "always_enabled" && !excluded)
                || activation.reason != (activation.approved ? "approved" : (excluded ? "excluded" : "awaiting_discovery"))
                || (excluded && activation.approved) || (argRequest.preference && (activation.approved || activation.preference != *argRequest.preference
                    || activation.revision < argRequest.expectedRevision || activation.revision > argRequest.expectedRevision + 1))) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
            }
            NpcDetailsResult result;
            result.requestGeneration = argRequest.requestGeneration;
            result.state = NpcDetailsState::READY;
            result.activation = std::move(activation);
            return result;
        }
        if (argRequest.customEdit) {
            const auto sent = parseBoundedJson(requestBody(argRequest));
            std::uint64_t revision = 0;
            std::string schema;
            if (!doc.is_object() || doc.size() != 6 || !sent.is_object() || !readText(doc, "schema", 32, schema) || schema != "chim.character_custom/1"
                || !doc.contains("context") || doc["context"] != json({{"game_instance_id", argRequest.instanceId}, {"client_id", argRequest.clientId},
                    {"context_revision", argRequest.contextRevision}, {"load_generation", argRequest.loadGeneration}})
                || !doc.contains("target") || doc["target"] != sent["target"] || !doc.contains("character_id") || doc["character_id"] != argRequest.characterId
                || !doc.contains("revision") || !readCount(doc["revision"], MAX_CONTEXT_REVISION, revision) || revision != argRequest.expectedRevision + 1
                || !doc.contains("custom") || doc["custom"] != argRequest.custom) {
                return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
            }
            NpcDetailsResult result;
            result.requestGeneration = argRequest.requestGeneration;
            result.state = NpcDetailsState::READY;
            result.custom = NpcCustom{revision, argRequest.custom};
            return result;
        }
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

        NpcDetails details;
        const auto character = doc.find("character");
        if (character == doc.end() || !character->is_object()) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        // Iterators of different JSON objects must not be compared, so the member is looked up here.
        const auto characterId = character->find("character_id");
        if (characterId == character->end() || !readCount(*characterId, MAX_CONTEXT_REVISION, details.characterId) || details.characterId == 0 ||
            !readOptionalText(*character, "display_name", MAX_NAME_BYTES, details.displayName) ||
            !readText(*character, "plugin_name", MAX_PLUGIN_BYTES, details.pluginName) || !readText(*character, "local_form_id", 6, details.localFormId)) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }
        // The name is cosmetic: two NPCs may share it, so only the plugin and local form ID identify one.
        if (asciiLower(details.pluginName) != asciiLower(argRequest.provenance.plugin) || details.localFormId != upperHex(argRequest.provenance.localFormId, 6)) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "identity_mismatch");
        }
        const auto profile = doc.find("profile");
        if (profile == doc.end() || !readProfile(*profile, details) || !readSettings(doc, details)) {
            return failure(argRequest, NpcDetailsState::UNAVAILABLE, "invalid_response");
        }

        NpcDetailsResult result;
        result.requestGeneration = argRequest.requestGeneration;
        result.state = NpcDetailsState::READY;
        result.details = std::move(details);
        return result;
    }

    // Serialized once by the caller, so a retry re-sends these exact bytes.
    std::string NpcDetailsMessages::discoverBody(const NpcDiscovery& argDiscovery) {
        const auto request = discoverRequest(argDiscovery);
        return request.is_null() ? std::string() : dumpJson(request);
    }

    // Compares against the request rebuilt from the same input, not a re-read of the sent text.
    // Each answered actor must match a sent rid, plugin and local form ID once; an approved actor
    // must be approved with an automatic or always_enabled preference, any other must be excluded.
    std::optional<std::vector<std::string>> NpcDetailsMessages::readDiscoverAck(const NpcDiscovery& argDiscovery, const std::string& argAck) {
        const auto request = discoverRequest(argDiscovery);
        const auto ack = parseBoundedJson(argAck);
        if (request.is_null()) {
            return std::nullopt;
        }
        const auto& actors = request["actors"];
        if (!ack.is_object() || !ack.contains("actors") || !ack["actors"].is_array() || ack["actors"].size() != actors.size()) {
            return std::nullopt;
        }
        for (const auto* key : {"request_id", "game_instance_id", "client_id", "context_revision", "load_generation"}) {
            if (!ack.contains(key) || ack[key] != request[key]) {
                return std::nullopt;
            }
        }
        std::vector<std::string> seen;
        std::vector<std::string> approved;
        for (const auto& actor : ack["actors"]) {
            if (!actor.is_object() || !actor.contains("approved") || !actor["approved"].is_boolean()
                || !actor.contains("rid") || !actor["rid"].is_string()) {
                return std::nullopt;
            }
            if (!actor.contains("revision") || !actor["revision"].is_number_unsigned() || actor["revision"].get<std::uint64_t>() == 0
                || !actor.contains("preference") || !actor.contains("reason")
                || (actor["approved"].get<bool>() && (actor["reason"] != "approved"
                    || (actor["preference"] != "automatic" && actor["preference"] != "always_enabled")))
                || (!actor["approved"].get<bool>() && (actor["reason"] != "excluded" || actor["preference"] != "excluded"))) {
                return std::nullopt;
            }
            const auto rid = actor["rid"].get<std::string>();
            if (std::find(seen.begin(), seen.end(), rid) != seen.end()) {
                return std::nullopt;
            }
            const auto match = std::find_if(actors.begin(), actors.end(), [&](const json& sent) {
                return sent["rid"] == actor["rid"] && actor.contains("plugin") && sent["plugin"] == actor["plugin"]
                    && actor.contains("local_form_id") && sent["local_form_id"] == actor["local_form_id"];
            });
            if (match == actors.end()) {
                return std::nullopt;
            }
            seen.push_back(rid);
            if (actor["approved"].get<bool>()) {
                approved.push_back(rid);
            }
        }
        return approved;
    }

    // The names the page and log use.
    const char* NpcDetailsMessages::stateName(NpcDetailsState argState) {
        switch (argState) {
        case NpcDetailsState::IDLE:
            return "idle";
        case NpcDetailsState::LOADING:
            return "loading";
        case NpcDetailsState::READY:
            return "ready";
        case NpcDetailsState::STALE:
            return "stale";
        case NpcDetailsState::OFFLINE:
            return "offline";
        case NpcDetailsState::UNKNOWN:
            return "unknown";
        case NpcDetailsState::UNAVAILABLE:
        default:
            return "unavailable";
        }
    }

    // The target status names the page uses.
    const char* NpcDetailsMessages::targetName(NpcTargetStatus argStatus) {
        switch (argStatus) {
        case NpcTargetStatus::OK:
            return "ok";
        case NpcTargetStatus::NOT_ALLOWED:
            return "not_allowed";
        case NpcTargetStatus::DYNAMIC:
            return "dynamic";
        case NpcTargetStatus::UNSUPPORTED:
            return "unsupported";
        case NpcTargetStatus::NONE:
        default:
            return "none";
        }
    }

    // The NPC Details part of a menu snapshot. Details are present only when ready; empty
    // strings stay empty so the page can show its own "Not set" placeholder.
    json npcPageJson(const NpcPageView& argView) {
        const auto& target = argView.target;
        json        view = {
            { "target",
              {
                  { "status", NpcDetailsMessages::targetName(target.status) },
                  { "name", target.status == NpcTargetStatus::NONE ? std::string() : target.name.substr(0, MAX_TARGET_NAME_BYTES) },
                  { "plugin", target.status == NpcTargetStatus::OK ? target.provenance.plugin : std::string() },
                  { "localFormId", target.status == NpcTargetStatus::OK ? upperHex(target.provenance.localFormId, 6) : std::string() },
              } },
            { "state", NpcDetailsMessages::stateName(argView.state) },
            { "reason", argView.reason },
            { "request", argView.request },
            { "details", nullptr },
        };
        // scope and uncertainRevision are additive; a page that predates them ignores them.
        view["customEdit"] = {{"state", NpcDetailsMessages::stateName(argView.customState)},
            {"reason", argView.customReason}, {"request", argView.customRequest},
            {"scope", argView.customScope}, {"uncertainRevision", argView.customUncertainRevision}};
        view["activation"] = {{"state", NpcDetailsMessages::stateName(argView.activationState)}, {"reason", argView.activationReason},
            {"request", argView.activationRequest}, {"value", nullptr}};
        if (argView.activation) {
            const auto& activation = *argView.activation;
            view["activation"]["value"] = {{"preference", activation.preference}, {"revision", activation.revision},
                {"approved", activation.approved}, {"reason", activation.reason}};
        }
        if (argView.state != NpcDetailsState::READY || !argView.details) {
            return view;
        }
        const auto& d = *argView.details;
        json        goals = json::array();
        for (const auto& goal : d.goals) {
            goals.push_back({ { "text", goal.text }, { "status", goal.status } });
        }
        json profile = { { "revision", d.profileRevision }, { "goals", goals } };
        for (const auto& field : PROFILE_FIELDS) {
            profile[field.key] = d.*field.member;
        }
        json preset = nullptr;
        if (d.hasPreset) {
            preset = { { "id", d.presetId }, { "label", d.presetLabel ? json(*d.presetLabel) : json(nullptr) }, { "status", d.presetStatus } };
        }
        view["details"] = {
            { "displayName", d.displayName ? json(*d.displayName) : json(nullptr) },
            { "plugin", d.pluginName },
            { "localFormId", d.localFormId },
            { "profile", profile },
            { "preset", preset },
            { "voice",
              {
                  { "state", d.voiceState },
                  { "engine", d.voiceEngine ? json(*d.voiceEngine) : json(nullptr) },
                  { "voiceId", d.voiceId ? json(*d.voiceId) : json(nullptr) },
              } },
            { "truncated", d.truncated },
        };
        return view;
    }

    // Compares the whole scope; the plugin is already lower-case on both sides.
    bool NpcCustomScope::operator==(const NpcCustomScope& argOther) const {
        return instanceId == argOther.instanceId && clientId == argOther.clientId && contextRevision == argOther.contextRevision
            && loadGeneration == argOther.loadGeneration && characterId == argOther.characterId && plugin == argOther.plugin
            && localFormId == argOther.localFormId;
    }

    // The request fields were validated before it was sent and the worker checked the answer
    // against them, so they describe the scope the server answered in.
    NpcCustomScope NpcCustomUncertainty::scopeOf(const NpcDetailsRequest& argRequest, std::uint64_t argCharacterId) {
        NpcCustomScope scope;
        scope.instanceId = argRequest.instanceId;
        scope.clientId = argRequest.clientId;
        scope.contextRevision = argRequest.contextRevision;
        scope.loadGeneration = argRequest.loadGeneration;
        scope.characterId = argCharacterId;
        scope.plugin = asciiLower(argRequest.provenance.plugin);
        scope.localFormId = argRequest.provenance.localFormId;
        return scope;
    }

    // The request was checked before it was accepted: IDs are hex (isHexId), plugin names printable
    // ASCII (isPluginName) and numbers decimal, so no field contains a newline, newline-separated
    // fields cannot run into each other and two scopes hash the same text only when they are equal.
    std::string NpcCustomUncertainty::scopeKey(const NpcCustomScope& argScope) {
        const auto text = std::string("chim.custom_scope/1\n") + argScope.instanceId + "\n" + argScope.clientId + "\n"
            + std::to_string(argScope.contextRevision) + "\n" + std::to_string(argScope.loadGeneration) + "\n"
            + std::to_string(argScope.characterId) + "\n" + argScope.plugin + "\n" + std::to_string(argScope.localFormId);
        return sha256Hex(text).substr(0, 32);
    }

    // Repeated attempts at one expected revision share a record; the newer generation replaces the
    // older one, whose result the worker will no longer deliver. Nothing is refused or evicted.
    std::size_t NpcCustomUncertainty::recordAttempt(const NpcCustomScope& argScope, std::uint64_t argExpectedRevision, std::uint64_t argRequestGeneration) {
        auto found = std::find_if(memberAttempts.begin(), memberAttempts.end(), [&](const Attempt& argAttempt) {
            return argAttempt.expectedRevision == argExpectedRevision && argAttempt.scope == argScope;
        });
        if (found == memberAttempts.end()) {
            memberAttempts.push_back(Attempt{argScope, argExpectedRevision, 0});
            found = memberAttempts.end() - 1;
        }
        found->request = argRequestGeneration;
        return static_cast<std::size_t>(std::count_if(memberAttempts.begin(), memberAttempts.end(),
            [&](const Attempt& argAttempt) { return argAttempt.scope == argScope; }));
    }

    // Under the server's monotonic profile revision, a row at or past argRevision can no longer
    // accept a save that expected an older revision. Equal revisions settle nothing.
    std::size_t NpcCustomUncertainty::settleBelow(const NpcCustomScope& argScope, std::uint64_t argRevision) {
        const auto before = memberAttempts.size();
        memberAttempts.erase(std::remove_if(memberAttempts.begin(), memberAttempts.end(), [&](const Attempt& argAttempt) {
            return argAttempt.expectedRevision < argRevision && argAttempt.scope == argScope;
        }), memberAttempts.end());
        return before - memberAttempts.size();
    }

    // A confirmed save at E + 1 makes every record of its scope up to E obsolete; an exact
    // revision_conflict at E proves the row has moved past E. Any other outcome, including
    // timeouts and other refusals, only consumes the correlation and keeps the record.
    std::size_t NpcCustomUncertainty::applyResult(const NpcDetailsResult& argResult) {
        if (argResult.requestGeneration == 0) {
            return 0;
        }
        for (auto& attempt : memberAttempts) {
            if (attempt.request != argResult.requestGeneration) {
                continue;
            }
            attempt.request = 0;
            const auto scope = attempt.scope;
            const auto expected = attempt.expectedRevision;
            if (argResult.state == NpcDetailsState::READY && argResult.custom && argResult.custom->revision == expected + 1) {
                return settleBelow(scope, argResult.custom->revision);
            }
            if (argResult.state == NpcDetailsState::STALE && argResult.reason == "revision_conflict") {
                return settleBelow(scope, expected + 1);
            }
            return 0;
        }
        return 0;
    }

    // Only records of exactly this scope count; others stay dormant.
    std::uint64_t NpcCustomUncertainty::highestUnknown(const NpcCustomScope& argScope) const {
        std::uint64_t highest = 0;
        for (const auto& attempt : memberAttempts) {
            if (attempt.scope == argScope) {
                highest = (std::max)(highest, attempt.expectedRevision);
            }
        }
        return highest;
    }

    // Keeps the API base; start() launches the thread.
    NpcDetailsWorker::NpcDetailsWorker(std::string argApiBase, Log& argLog, std::function<void()> argNotify, bool argActivation, bool argCustom) :
        memberApiBase(std::move(argApiBase)), memberActivation(argActivation), memberCustom(argCustom), memberLog(argLog), memberNotify(std::move(argNotify)) {
        memberFetch = [this](const std::string& argBody) { return httpFetch(argBody); };
    }

    // Keeps the replacement exchange; start() launches the thread.
    NpcDetailsWorker::NpcDetailsWorker(Fetch argFetch, Log& argLog, std::function<void()> argNotify, bool argActivation, bool argCustom) :
        memberActivation(argActivation), memberCustom(argCustom), memberFetch(std::move(argFetch)), memberLog(argLog), memberNotify(std::move(argNotify)) {}

    // The thread uses this object, so it is joined first.
    NpcDetailsWorker::~NpcDetailsWorker() {
        stop();
    }

    // A thread that cannot be created leaves the worker off; submit() then refuses.
    bool NpcDetailsWorker::start() {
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
                    memberLog.writeFailure("npc_details_worker_aborted", {}, {}, std::current_exception());
                    abandonAfterAbort();
                }
            });
        } catch (...) {
            memberLog.write("npc_details_disabled", "reason=worker_start_failed");
            return false;
        }
        memberRunning = true;
        return true;
    }

    // Wakes the thread and joins it; the exchange in flight is bounded by REQUEST_TIMEOUT.
    void NpcDetailsWorker::stop() {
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
    bool NpcDetailsWorker::submit(const NpcDetailsRequest& argRequest) {
        if (argRequest.activation != memberActivation || argRequest.customEdit != memberCustom || NpcDetailsMessages::requestBody(argRequest).empty()) {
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
    void NpcDetailsWorker::cancel(std::uint64_t argGeneration) {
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
    std::optional<NpcDetailsResult> NpcDetailsWorker::takeResult() {
        std::lock_guard lock(memberMutex);
        auto            result = std::move(memberResult);
        memberResult.reset();
        return result;
    }

    // One request at a time. A result is kept only when its request was not cancelled or
    // replaced meanwhile; then the owner is notified, outside the lock. The request is
    // moved out of the slot and its generation is formatted into a stack buffer, so taking
    // work does not allocate in the Release build. Building the body, the exchange and
    // reading the answer run in one catch-all and end as client_error; the result line is
    // best effort and the notifier is contained. What can still escape is a mutex or
    // condition variable failure (or a failure while setting the fallback result); the
    // thread entry then calls abandonAfterAbort with the generation in flight still recorded.
    void NpcDetailsWorker::run() {
        for (;;) {
            std::optional<NpcDetailsRequest> request;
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

            NpcDetailsResult result;
            try {
                result = NpcDetailsMessages::readResponse(*request, memberFetch(NpcDetailsMessages::requestBody(*request)));
            } catch (...) {
                memberLog.writeFailure("npc_details_failed", "request_generation=", generationText, std::current_exception());
                result = failure(*request, NpcDetailsState::UNAVAILABLE, "client_error");
            }
            try {
                memberLog.write("npc_details_result", std::string("request_generation=") + generationText + " state=" +
                                                          NpcDetailsMessages::stateName(result.state) + " reason=" + result.reason);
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

    // Recovery after the worker loop ended with an exception. Under the worker mutex it marks
    // the worker stopped (submit() then returns false and the page shows not_submitted),
    // drops the waiting request and the record of the one in flight, and keeps an UNAVAILABLE
    // client_error result for the newest of the two, so a waiting request that superseded
    // the one in flight is the one that settles. Nothing is kept when stop() already ran or
    // that generation was cancelled (Close, reopen), and no HTTP runs here. The result
    // reason fits the short-string buffer and every move is noexcept, so in the Release
    // build settling needs no allocation; the recovered log line is best effort. This is not
    // a no-terminate guarantee: in MSVC Debug builds a noexcept std::string move allocates
    // and calls std::terminate if that fails, and if the mutex itself fails (stage=take)
    // nothing is settled and the page stays on loading (Back and Close still work) until
    // the menu closes. That failure is logged; there is no other place left to report it.
    void NpcDetailsWorker::abandonAfterAbort() noexcept {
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
                    NpcDetailsResult result;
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
                memberLog.write("npc_details_recovered", std::string("request_generation=") + generationText + (deliver ? " outcome=client_error" : " outcome=none"));
            } catch (...) {
                // The line could not be built; the result is still delivered.
            }
            if (deliver) {
                notifyOwner(generationText);
            }
        } catch (...) {
            memberLog.writeFailure("npc_details_recovery_error", "stage=", stage, std::current_exception());
        }
    }

    // The notifier only queues game-thread work and handles its own queueing failure; if it
    // throws anyway, the failure is logged and the result stays in the slot until the owner
    // next calls takeResult().
    void NpcDetailsWorker::notifyOwner(const char* argGeneration) noexcept {
        if (!memberNotify) {
            return;
        }
        try {
            memberNotify();
        } catch (...) {
            memberLog.writeFailure("npc_details_notify_failed", "request_generation=", argGeneration, std::current_exception());
        }
    }

    // POST through the shared bounded client with the response cap raised to the
    // route's 64 KiB; no Origin header is sent and no proxy is configured.
    NpcHttpResponse NpcDetailsWorker::httpFetch(const std::string& argBody) const {
        NpcHttpResponse out;
        auto            client = makeApiClient(memberApiBase, REQUEST_TIMEOUT);
        client.set_payload_max_length(NpcDetailsMessages::MAX_RESPONSE_BYTES);
        const auto response = memberCustom ? client.Patch(NpcDetailsMessages::CUSTOM_ROUTE, argBody, "application/json")
            : client.Post(memberActivation ? NpcDetailsMessages::ACTIVATION_ROUTE : NpcDetailsMessages::ROUTE, argBody, "application/json");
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
