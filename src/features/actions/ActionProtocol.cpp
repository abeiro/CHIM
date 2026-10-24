// S37 action notification and claim reading, claim, result and registration bodies, and the
// per-load action ledger (see ActionProtocol.h).

#include "features/actions/ActionProtocol.h"

#include "json_http.h"
#include "requests.h"

#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <map>
#include <set>
#include <string_view>

namespace chim {
    namespace {
        using json = nlohmann::json;

        constexpr auto          READY_EVENT = "action.ready";
        constexpr auto          RESULT_TYPE = "game.action.result";
        constexpr auto          CLAIM_PATH_PREFIX = "/api/v1/game/actions/";
        constexpr std::uint32_t PLAYER_RID = 0x00000014;
        constexpr std::size_t   MAX_CODE_CHARS = 48;
        constexpr std::uint32_t MAX_LOOK_SECONDS = 10;
        // to_char(...'MS') drops sub-millisecond digits, so two server times taken in one
        // statement may differ from their exact interval by one millisecond.
        constexpr std::int64_t  TIMESTAMP_ROUNDING_MS = 1;

        // Path words of the server's fixed action routes; an action can never have one as its ID.
        bool reservedActionId(const std::string& argId) {
            return argId == "register" || argId == "request" || argId == "results";
        }

        // True when the value is an object with exactly these keys and no others.
        bool hasExactKeys(const json& argValue, std::initializer_list<const char*> argKeys) {
            if (!argValue.is_object() || argValue.size() != argKeys.size()) {
                return false;
            }
            return std::all_of(argKeys.begin(), argKeys.end(), [&argValue](const char* argKey) {
                return argValue.contains(argKey);
            });
        }

        // Returns a string member, or nullptr when it is missing or not a string.
        const std::string* stringMember(const json& argObject, const char* argKey) {
            const auto it = argObject.find(argKey);
            return it != argObject.end() && it->is_string() ? &it->get_ref<const std::string&>() : nullptr;
        }

        // An integer member within [argMin, argMax]. Floats, booleans, strings and values out of
        // range are refused, checked in the value's own signedness before any conversion.
        bool integerMember(const json& argObject, const char* argKey, std::uint64_t argMin, std::uint64_t argMax, std::uint64_t& argOut) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end() || !it->is_number_integer()) {
                return false;
            }
            std::uint64_t value = 0;
            if (it->is_number_unsigned()) {
                value = it->get<std::uint64_t>();
            } else {
                const auto signedValue = it->get<std::int64_t>();
                if (signedValue < 0) {
                    return false;
                }
                value = static_cast<std::uint64_t>(signedValue);
            }
            if (value < argMin || value > argMax) {
                return false;
            }
            argOut = value;
            return true;
        }

        // True when every character is a lowercase hex digit and the length is exactly argLength.
        bool lowerHex(const std::string& argText, std::size_t argLength) {
            return argText.size() == argLength && std::all_of(argText.begin(), argText.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            });
        }

        // A bound NPC's runtime form ID: 8 uppercase hex digits, not a dynamic FF reference,
        // not zero and not the player, who is never an action actor or target.
        bool parseNpcRid(const json& argValue, std::uint32_t& argOut) {
            if (!argValue.is_string()) {
                return false;
            }
            const auto& text = argValue.get_ref<const std::string&>();
            if (text.size() != 8 || !std::all_of(text.begin(), text.end(), [](char c) {
                    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
                })) {
                return false;
            }
            std::uint32_t value = 0;
            for (const char c : text) {
                value = (value << 4) | static_cast<std::uint32_t>(c <= '9' ? c - '0' : c - 'A' + 10);
            }
            if (value == 0 || value == PLAYER_RID || (value >> 24) == 0xFF) {
                return false;
            }
            argOut = value;
            return true;
        }

        // Reads exactly two decimal digits at argText[argAt].
        bool twoDigits(const std::string& argText, std::size_t argAt, int& argOut) {
            const char high = argText[argAt];
            const char low = argText[argAt + 1];
            if (high < '0' || high > '9' || low < '0' || low > '9') {
                return false;
            }
            argOut = (high - '0') * 10 + (low - '0');
            return true;
        }

        // Days from 1970-01-01 to a proleptic Gregorian date (Howard Hinnant's days_from_civil).
        std::int64_t daysFromCivil(int argYear, int argMonth, int argDay) {
            const int          year = argMonth <= 2 ? argYear - 1 : argYear;
            const int          era = (year >= 0 ? year : year - 399) / 400;
            const int          yearOfEra = year - era * 400;
            const int          dayOfYear = (153 * (argMonth + (argMonth > 2 ? -3 : 9)) + 2) / 5 + argDay - 1;
            const int          dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
            return static_cast<std::int64_t>(era) * 146097 + dayOfEra - 719468;
        }

        // Reads the server's UTC time format "YYYY-MM-DDTHH:MM:SS.mmmZ" as milliseconds since
        // 1970. Every field is range-checked, including the day of the month, so a malformed
        // time is refused instead of being normalized into another one.
        bool parseServerTime(const json& argValue, std::int64_t& argOut) {
            if (!argValue.is_string()) {
                return false;
            }
            const auto& text = argValue.get_ref<const std::string&>();
            if (text.size() != 24 || text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' || text[16] != ':' ||
                text[19] != '.' || text[23] != 'Z') {
                return false;
            }
            int century = 0;
            int yearInCentury = 0;
            int month = 0;
            int day = 0;
            int hour = 0;
            int minute = 0;
            int second = 0;
            int milliHigh = 0;
            const char milliLow = text[22];
            if (!twoDigits(text, 0, century) || !twoDigits(text, 2, yearInCentury) || !twoDigits(text, 5, month) || !twoDigits(text, 8, day) ||
                !twoDigits(text, 11, hour) || !twoDigits(text, 14, minute) || !twoDigits(text, 17, second) || !twoDigits(text, 20, milliHigh) ||
                milliLow < '0' || milliLow > '9') {
                return false;
            }
            const int  year = century * 100 + yearInCentury;
            const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
            const int  monthDays[12] = { 31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
            if (year < 1970 || month < 1 || month > 12 || day < 1 || day > monthDays[month - 1] || hour > 23 || minute > 59 || second > 59) {
                return false;
            }
            const std::int64_t seconds = daysFromCivil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
            argOut = seconds * 1000 + milliHigh * 10 + (milliLow - '0');
            return true;
        }

        // True for 1 to argMaxChars code points of valid UTF-8 without C0 controls or DEL,
        // the rule the server applies to result messages.
        bool validMessage(const std::string& argText, std::size_t argMaxChars) {
            std::size_t chars = 0;
            std::size_t at = 0;
            while (at < argText.size()) {
                const auto lead = static_cast<unsigned char>(argText[at]);
                std::size_t   length = 0;
                std::uint32_t codePoint = 0;
                if (lead < 0x80) {
                    if (lead < 0x20 || lead == 0x7F) {
                        return false;
                    }
                    length = 1;
                    codePoint = lead;
                } else if (lead >= 0xC2 && lead <= 0xDF) {
                    length = 2;
                    codePoint = lead & 0x1F;
                } else if (lead >= 0xE0 && lead <= 0xEF) {
                    length = 3;
                    codePoint = lead & 0x0F;
                } else if (lead >= 0xF0 && lead <= 0xF4) {
                    length = 4;
                    codePoint = lead & 0x07;
                } else {
                    return false;
                }
                if (at + length > argText.size()) {
                    return false;
                }
                for (std::size_t i = 1; i < length; ++i) {
                    const auto next = static_cast<unsigned char>(argText[at + i]);
                    if ((next & 0xC0) != 0x80) {
                        return false;
                    }
                    codePoint = (codePoint << 6) | (next & 0x3F);
                }
                // Overlong forms, UTF-16 surrogates and values past U+10FFFF are not valid UTF-8.
                const bool overlong = (length == 3 && codePoint < 0x800) || (length == 4 && codePoint < 0x10000);
                if (overlong || (codePoint >= 0xD800 && codePoint <= 0xDFFF) || codePoint > 0x10FFFF) {
                    return false;
                }
                at += length;
                ++chars;
            }
            return chars >= 1 && chars <= argMaxChars;
        }

        // An upper snake case result code: a capital letter, then up to 47 capitals, digits or underscores.
        bool validResultCode(const std::string& argCode) {
            if (argCode.empty() || argCode.size() > MAX_CODE_CHARS || argCode[0] < 'A' || argCode[0] > 'Z') {
                return false;
            }
            return std::all_of(argCode.begin(), argCode.end(), [](char c) {
                return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
            });
        }

        // The catalogue type for a server action type name; false for any other name.
        bool parseActionType(const std::string& argName, ActionType& argOut) {
            if (argName == "chim:follow") {
                argOut = ActionType::FOLLOW;
                return true;
            }
            if (argName == "chim:look_at") {
                argOut = ActionType::LOOK_AT;
                return true;
            }
            return false;
        }

        // Reads the parameters of one action type exactly as the catalogue declares them:
        // chim:follow takes only distance ("near", "normal" or "far"), chim:look_at only an
        // integer duration_seconds from 1 to 10. Extra, missing or mistyped values are refused.
        bool parseParams(const json& argParams, ActionRequest& argRequest) {
            if (argRequest.type == ActionType::FOLLOW) {
                if (!hasExactKeys(argParams, { "distance" })) {
                    return false;
                }
                const auto* distance = stringMember(argParams, "distance");
                if (!distance) {
                    return false;
                }
                if (*distance == "near") {
                    argRequest.followDistance = FollowDistance::NEAR_RANGE;
                } else if (*distance == "normal") {
                    argRequest.followDistance = FollowDistance::NORMAL_RANGE;
                } else if (*distance == "far") {
                    argRequest.followDistance = FollowDistance::FAR_RANGE;
                } else {
                    return false;
                }
                return true;
            }
            std::uint64_t seconds = 0;
            if (!hasExactKeys(argParams, { "duration_seconds" }) || !integerMember(argParams, "duration_seconds", 1, MAX_LOOK_SECONDS, seconds)) {
                return false;
            }
            argRequest.lookSeconds = static_cast<std::uint32_t>(seconds);
            return true;
        }

        // The server's name for a follow distance.
        const char* distanceName(FollowDistance argDistance) {
            switch (argDistance) {
                case FollowDistance::NEAR_RANGE:
                    return "near";
                case FollowDistance::FAR_RANGE:
                    return "far";
                case FollowDistance::NORMAL_RANGE:
                default:
                    return "normal";
            }
        }

        // The parameters of a typed request as the server stores them, so the echo matches exactly.
        json paramsJson(const ActionRequest& argRequest) {
            if (argRequest.type == ActionType::FOLLOW) {
                return { { "distance", distanceName(argRequest.followDistance) } };
            }
            return { { "duration_seconds", argRequest.lookSeconds } };
        }

        // The server's error code when it is one of argKnown; anything else is reported as
        // unexpected, so a log line never carries free text from a response.
        std::string refusalCode(const std::string& argBody, std::initializer_list<const char*> argKnown) {
            const auto doc = parseBoundedJson(argBody);
            const auto* error = doc.is_object() ? stringMember(doc, "error") : nullptr;
            if (error) {
                for (const char* known : argKnown) {
                    if (*error == known) {
                        return *error;
                    }
                }
            }
            return "unexpected_refusal";
        }

        // The capabilities of the server catalogue (ActionsManager); a name outside it is never registered.
        bool knownCapability(const std::string& argName) {
            return argName == ActionProtocol::capabilityName(ActionType::FOLLOW) || argName == ActionProtocol::capabilityName(ActionType::LOOK_AT);
        }

        // The plugin file name rule of the server's CharacterManager::identity(): 1-256 printable
        // ASCII characters without "*/:<>?\| followed by .esm, .esp or .esl, compared in lower case.
        bool validPluginName(const std::string& argPlugin) {
            if (argPlugin.size() < 5 || argPlugin.size() > 260) {
                return false;
            }
            std::string lower;
            lower.reserve(argPlugin.size());
            for (const char c : argPlugin) {
                if (c < 0x20 || c > 0x7E || std::string_view("\"*/:<>?\\|").find(c) != std::string_view::npos) {
                    return false;
                }
                lower += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
            }
            const auto suffix = std::string_view(lower).substr(lower.size() - 4);
            return suffix == ".esm" || suffix == ".esp" || suffix == ".esl";
        }

        // Why the server would refuse this binding on its own, or nullptr. The plugin-local ID
        // must agree with the rid as the server checks it: 12 bits in a light (FE) plugin, else 24.
        const char* bindingRefusal(const ActionBinding& argBinding) {
            if (argBinding.rid == 0) {
                return "invalid_rid";
            }
            if (argBinding.rid == PLAYER_RID) {
                return "player";
            }
            const auto modIndex = argBinding.rid >> 24;
            if (modIndex == 0xFF) {
                return "dynamic_reference";
            }
            if (!validPluginName(argBinding.plugin)) {
                return "invalid_plugin";
            }
            const auto expected = modIndex == 0xFE ? (argBinding.rid & 0xFFF) : (argBinding.rid & 0xFFFFFF);
            return argBinding.localFormId == expected ? nullptr : "provenance_mismatch";
        }

        // The server's identity key for a binding: lower case plugin name and plugin-local ID.
        std::string provenanceKey(const ActionBinding& argBinding) {
            std::string key;
            for (const char c : argBinding.plugin) {
                key += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
            }
            return key + "#" + std::to_string(argBinding.localFormId);
        }

        // Builds an INVALID claim reading with its reason.
        ClaimResponse invalidClaim(const char* argReason) {
            ClaimResponse response;
            response.status = ClaimStatus::INVALID;
            response.errorCode = argReason;
            return response;
        }

        // A runtime form ID as 8 uppercase hex digits for log lines.
        std::string ridText(std::uint32_t argRid) {
            char text[9] = {};
            std::snprintf(text, sizeof(text), "%08X", static_cast<unsigned>(argRid));
            return std::string(text);
        }
    }

    // Each check names its own refusal reason, so a log line says which rule failed.
    std::string ActionProtocol::parseReady(const std::string& argDataJson, ActionReady& argOut) {
        const auto data = parseBoundedJson(argDataJson);
        const auto* event = data.is_object() ? stringMember(data, "event") : nullptr;
        if (!event || *event != READY_EVENT) {
            return "not_action_ready";
        }
        if (!hasExactKeys(data, { "event", "probe_id", "action_id", "game_instance_id", "context_revision", "load_generation" })) {
            return "malformed_notification";
        }
        const auto* actionId = stringMember(data, "action_id");
        const auto* probeId = stringMember(data, "probe_id");
        const auto* instanceId = stringMember(data, "game_instance_id");
        if (!actionId || !validRequestId(*actionId)) {
            return "invalid_action_id";
        }
        if (reservedActionId(*actionId)) {
            return "reserved_action_id";
        }
        if (!probeId || *probeId != *actionId) {
            return "probe_mismatch";
        }
        std::uint64_t revision = 0;
        std::uint64_t load = 0;
        if (!instanceId || !lowerHex(*instanceId, 32) || !integerMember(data, "context_revision", 1, MAX_SAFE_INTEGER, revision) ||
            !integerMember(data, "load_generation", 0, 0xFFFFFFFFULL, load)) {
            return "invalid_fences";
        }
        argOut.actionId = *actionId;
        argOut.instanceId = *instanceId;
        argOut.contextRevision = revision;
        argOut.loadGeneration = static_cast<std::uint32_t>(load);
        return {};
    }

    // The server claims only in the exact current, ready context, so a stale notification is
    // dropped here instead of spending its one claim on a certain refusal.
    std::string ActionProtocol::checkReadyContext(const ActionReady& argReady, const ContextSnapshot& argContext) {
        if (argReady.instanceId != argContext.instanceId) {
            return "wrong_game_instance";
        }
        if (argContext.clientId.empty()) {
            return "disconnected";
        }
        if (!argContext.ready) {
            return "not_ready";
        }
        if (argReady.contextRevision != argContext.revision) {
            return "context_changed";
        }
        if (argReady.loadGeneration != argContext.loadGeneration) {
            return "load_changed";
        }
        return {};
    }

    // Copies the notified action and the context the claim is sent in.
    ActionClaimRequest ActionProtocol::makeClaimRequest(const ActionReady& argReady, const ContextSnapshot& argContext) {
        return { argReady.actionId, argContext.instanceId, argContext.clientId, argContext.revision, argContext.loadGeneration };
    }

    // The action ID was validated by parseReady(), so it is safe inside the path.
    std::string ActionProtocol::claimPath(const std::string& argActionId) {
        return std::string(CLAIM_PATH_PREFIX) + argActionId + "/claim";
    }

    // Serializes the four claim fences.
    std::string ActionProtocol::claimBody(const ActionClaimRequest& argRequest) {
        const json body = { { "game_instance_id", argRequest.instanceId }, { "client_id", argRequest.clientId },
            { "context_revision", argRequest.contextRevision }, { "load_generation", argRequest.loadGeneration } };
        return dumpJson(body);
    }

    // Reads the whole response before anything is trusted: the top level, the execute
    // block, the stored action record and the deadlines. The execute block and the record
    // must agree on the action, type, parameters and load, and both must belong to exactly
    // the claim that was sent. The claim token is copied only once every check has passed.
    ClaimResponse ActionProtocol::parseClaimResponse(int argHttpStatus, const std::string& argBody, const ActionClaimRequest& argRequest) {
        if (argHttpStatus != 200) {
            ClaimResponse response;
            response.status = ClaimStatus::REFUSED;
            response.errorCode = refusalCode(argBody, { "already_claimed", "action_ended", "claim_fenced", "stale_context", "action_withdrawn",
                "claim_expired", "invalid_claim", "unknown_action", "invalid_payload", "invalid_fences", "service_unavailable" });
            return response;
        }
        const auto doc = parseBoundedJson(argBody);
        if (!hasExactKeys(doc, { "claimed", "claim_token", "execute", "action" }) || doc["claimed"] != true) {
            return invalidClaim("malformed_claim");
        }
        const auto* token = stringMember(doc, "claim_token");
        if (!token || !lowerHex(*token, 64)) {
            return invalidClaim("invalid_token");
        }
        const auto& execute = doc["execute"];
        const auto& action = doc["action"];
        if (!hasExactKeys(execute, { "action_id", "action_type", "actor_rid", "target_rid", "params", "load_generation" }) ||
            !hasExactKeys(action, { "schema", "action_id", "action_type", "source", "actor_character_id", "target_character_id", "params",
                                      "game_instance_id", "client_id", "context_revision", "load_generation", "status", "reason", "result",
                                      "created_at", "dispatch_by", "dispatched_at", "claimed_at", "result_by", "ended_at" })) {
            return invalidClaim("malformed_claim");
        }

        // The claim must be for exactly the action, client, revision and load that were sent.
        const auto* executeId = stringMember(execute, "action_id");
        const auto* actionIdText = stringMember(action, "action_id");
        const auto* instanceId = stringMember(action, "game_instance_id");
        const auto* clientId = stringMember(action, "client_id");
        const auto* schema = stringMember(action, "schema");
        std::uint64_t executeLoad = 0;
        std::uint64_t actionLoad = 0;
        std::uint64_t revision = 0;
        if (!executeId || !actionIdText || !instanceId || !clientId || !schema || *schema != ACTION_SCHEMA ||
            *executeId != argRequest.actionId || *actionIdText != argRequest.actionId || *instanceId != argRequest.instanceId ||
            *clientId != argRequest.clientId || !integerMember(execute, "load_generation", 0, 0xFFFFFFFFULL, executeLoad) ||
            !integerMember(action, "load_generation", 0, 0xFFFFFFFFULL, actionLoad) || executeLoad != argRequest.loadGeneration ||
            actionLoad != argRequest.loadGeneration || !integerMember(action, "context_revision", 1, MAX_SAFE_INTEGER, revision) ||
            revision != argRequest.contextRevision) {
            return invalidClaim("claim_mismatch");
        }

        // A claimed action is still dispatched: no reason, result or end time yet.
        const auto* status = stringMember(action, "status");
        const auto* source = stringMember(action, "source");
        if (!status || *status != "dispatched" || !source || (*source != "manual" && *source != "ai") || !action["reason"].is_null() ||
            !action["result"].is_null() || !action["ended_at"].is_null()) {
            return invalidClaim("not_dispatched");
        }

        ActionRequest request;
        const auto* executeType = stringMember(execute, "action_type");
        const auto* actionType = stringMember(action, "action_type");
        if (!executeType || !actionType || *executeType != *actionType || !parseActionType(*executeType, request.type)) {
            return invalidClaim("unknown_action_type");
        }
        if (execute["params"] != action["params"] || !parseParams(execute["params"], request)) {
            return invalidClaim("invalid_params");
        }
        // Both catalogue actions act on one other NPC: two distinct identities and two distinct rids.
        std::uint32_t actorRid = 0;
        std::uint32_t targetRid = 0;
        if (!integerMember(action, "actor_character_id", 1, MAX_SAFE_INTEGER, request.actorCharacterId) ||
            !integerMember(action, "target_character_id", 1, MAX_SAFE_INTEGER, request.targetCharacterId) ||
            request.actorCharacterId == request.targetCharacterId) {
            return invalidClaim("invalid_target");
        }
        if (!parseNpcRid(execute["actor_rid"], actorRid) || !parseNpcRid(execute["target_rid"], targetRid) || actorRid == targetRid) {
            return invalidClaim("invalid_rid");
        }

        // The deadline comes from the server's own times, so no clock comparison across machines is needed.
        std::int64_t createdAt = 0;
        std::int64_t dispatchBy = 0;
        std::int64_t dispatchedAt = 0;
        std::int64_t claimedAt = 0;
        std::int64_t resultBy = 0;
        if (!parseServerTime(action["created_at"], createdAt) || !parseServerTime(action["dispatch_by"], dispatchBy) ||
            !parseServerTime(action["dispatched_at"], dispatchedAt) || !parseServerTime(action["claimed_at"], claimedAt) ||
            !parseServerTime(action["result_by"], resultBy)) {
            return invalidClaim("invalid_deadline");
        }
        const std::int64_t budget = resultBy - claimedAt;
        if (createdAt > dispatchedAt || dispatchedAt > claimedAt || resultBy - dispatchedAt > RESULT_TTL_MS + TIMESTAMP_ROUNDING_MS ||
            budget < 1 || budget > RESULT_TTL_MS) {
            return invalidClaim("invalid_deadline");
        }

        ClaimResponse response;
        response.status = ClaimStatus::CLAIMED;
        response.claim = { argRequest.actionId, argRequest.instanceId, argRequest.clientId, argRequest.contextRevision, argRequest.loadGeneration,
            request, actorRid, targetRid, budget, *token };
        return response;
    }

    // The echo is rebuilt from the typed request; the server compares it with the stored
    // request and refuses any difference. A failed outcome uses the error envelope.
    ResultBody ActionProtocol::buildResultBody(const ActionClaim& argClaim, const ActionOutcome& argOutcome) {
        ResultBody built;
        json       outcome = json::object();
        if (argOutcome.completed) {
            if (!argOutcome.code.empty()) {
                built.errorCode = "completed_with_code";
                return built;
            }
            if (!argOutcome.message.empty()) {
                if (!validMessage(argOutcome.message, MAX_MESSAGE_CHARS)) {
                    built.errorCode = "invalid_message";
                    return built;
                }
                outcome["message"] = argOutcome.message;
            }
        } else {
            if (!validResultCode(argOutcome.code)) {
                built.errorCode = "invalid_code";
                return built;
            }
            if (!validMessage(argOutcome.message, MAX_MESSAGE_CHARS)) {
                built.errorCode = "invalid_message";
                return built;
            }
            outcome = { { "code", argOutcome.code }, { "message", argOutcome.message } };
        }
        const json echo = { { "action_type", typeName(argClaim.request.type) }, { "actor_character_id", argClaim.request.actorCharacterId },
            { "target_character_id", argClaim.request.targetCharacterId }, { "params", paramsJson(argClaim.request) } };
        json body = { { "type", RESULT_TYPE }, { "action_id", argClaim.actionId }, { "claim_token", argClaim.claimToken },
            { "game_instance_id", argClaim.instanceId }, { "client_id", argClaim.clientId }, { "load_generation", argClaim.loadGeneration },
            { "action", echo }, { "status", argOutcome.completed ? "completed" : "failed" } };
        body[argOutcome.completed ? "result" : "error"] = outcome;
        built.body = dumpJson(body);
        return built;
    }

    // Names are the server's stored identifiers.
    const char* ActionProtocol::typeName(ActionType argType) {
        return argType == ActionType::LOOK_AT ? "chim:look_at" : "chim:follow";
    }

    // Names are the server catalogue's capability identifiers.
    const char* ActionProtocol::capabilityName(ActionType argType) {
        return argType == ActionType::LOOK_AT ? "action.look_at.v1" : "action.follow.v1";
    }

    // Everything a log line needs to identify the claim, and nothing secret.
    std::string ActionProtocol::logFields(const ActionClaim& argClaim) {
        return "action_id=" + argClaim.actionId + " action_type=" + typeName(argClaim.request.type) + " actor_rid=" + ridText(argClaim.actorRid) +
               " target_rid=" + ridText(argClaim.targetRid) + " load_generation=" + std::to_string(argClaim.loadGeneration) +
               " result_budget_ms=" + std::to_string(argClaim.resultBudgetMs);
    }

    // Capabilities are filtered to the catalogue first. Bindings are then checked one by one
    // and against each other: a rid or a provenance that appears on more than one binding is
    // ambiguous, so every binding sharing it is left out rather than guessing which is right.
    Registration ActionProtocol::buildRegistration(const ContextSnapshot& argContext, const std::vector<std::string>& argCapabilities,
        const std::vector<ActionBinding>& argBindings) {
        Registration registration;
        const auto drop = [&registration](const std::string& argWhat, const char* argReason) {
            ++registration.droppedCount;
            if (registration.dropped.size() < MAX_DROPPED_REPORTED) {
                registration.dropped.push_back(argWhat + " " + argReason);
            }
        };

        for (const auto& capability : argCapabilities) {
            if (!knownCapability(capability)) {
                drop("capability", "unknown_capability");
            } else if (std::find(registration.capabilities.begin(), registration.capabilities.end(), capability) == registration.capabilities.end()) {
                registration.capabilities.push_back(capability);
            }
        }
        std::sort(registration.capabilities.begin(), registration.capabilities.end());

        const auto examined = (std::min)(argBindings.size(), MAX_BINDING_CANDIDATES);
        if (argBindings.size() > examined) {
            // Everything past the candidate limit is counted but named only once.
            registration.droppedCount += argBindings.size() - examined;
            if (registration.dropped.size() < MAX_DROPPED_REPORTED) {
                registration.dropped.push_back("bindings over_candidate_limit");
            }
        }
        std::map<std::uint32_t, std::size_t> ridUses;
        std::map<std::string, std::set<std::uint32_t>> provenanceRids;
        for (std::size_t i = 0; i < examined; ++i) {
            ++ridUses[argBindings[i].rid];
            provenanceRids[provenanceKey(argBindings[i])].insert(argBindings[i].rid);
        }
        json bindings = json::array();
        for (std::size_t i = 0; i < examined; ++i) {
            const auto& binding = argBindings[i];
            const char* refusal = bindingRefusal(binding);
            if (!refusal && ridUses[binding.rid] > 1) {
                refusal = "shared_rid";
            } else if (!refusal && provenanceRids[provenanceKey(binding)].size() > 1) {
                refusal = "shared_provenance";
            } else if (!refusal && bindings.size() >= MAX_BINDINGS) {
                refusal = "over_limit";
            }
            if (refusal) {
                drop(ridText(binding.rid), refusal);
                continue;
            }
            char localId[7] = {};
            std::snprintf(localId, sizeof(localId), "%06X", static_cast<unsigned>(binding.localFormId));
            bindings.push_back({ { "rid", ridText(binding.rid) }, { "plugin", binding.plugin }, { "local_form_id", localId } });
            registration.bindings.push_back(binding);
        }
        if (registration.capabilities.empty() || bindings.empty()) {
            return registration;
        }
        const json body = { { "game_instance_id", argContext.instanceId }, { "client_id", argContext.clientId },
            { "context_revision", argContext.revision }, { "load_generation", argContext.loadGeneration },
            { "capabilities", registration.capabilities }, { "bindings", bindings } };
        registration.body = dumpJson(body);
        return registration;
    }

    // A 201 must say registered and a 200 duplicate. The server answers with the character ID
    // it resolved each sent binding to; the rid is matched as exact text against what was
    // sent, so the mapping kept for claims is exactly the server's, never a guess. A refusal
    // keeps only an allowlisted error code.
    RegistrationResponse ActionProtocol::parseRegistrationResponse(int argHttpStatus, const std::string& argBody, const std::vector<ActionBinding>& argSent) {
        RegistrationResponse response;
        if (argHttpStatus != 200 && argHttpStatus != 201) {
            response.errorCode = refusalCode(argBody, { "service_unavailable", "invalid_payload", "invalid_fences", "invalid_binding",
                "identity_rejected", "invalid_capabilities", "no_context", "stale_context", "character_not_found", "registration_conflict" });
            return response;
        }
        const auto doc = parseBoundedJson(argBody);
        const bool created = argHttpStatus == 201;
        if (!hasExactKeys(doc, { "registered", "duplicate", "available_manual", "bindings" }) || doc["registered"] != created ||
            doc["duplicate"] != !created || !doc["available_manual"].is_array() || !doc["bindings"].is_array() ||
            doc["bindings"].size() != argSent.size()) {
            response.errorCode = "malformed_response";
            return response;
        }
        std::map<std::string, std::size_t> sentByRid;
        for (std::size_t i = 0; i < argSent.size(); ++i) {
            sentByRid.emplace(ridText(argSent[i].rid), i);
        }
        std::set<std::size_t>          matched;
        std::set<std::uint64_t>        characterIds;
        std::vector<RegisteredBinding> bindings;
        for (const auto& stored : doc["bindings"]) {
            std::uint64_t characterId = 0;
            const auto*   rid = hasExactKeys(stored, { "character_id", "rid" }) ? stringMember(stored, "rid") : nullptr;
            if (!rid || !integerMember(stored, "character_id", 1, MAX_SAFE_INTEGER, characterId)) {
                response.errorCode = "malformed_binding";
                return response;
            }
            const auto sent = sentByRid.find(*rid);
            if (sent == sentByRid.end() || !matched.insert(sent->second).second) {
                response.errorCode = sent == sentByRid.end() ? "unknown_binding_rid" : "repeated_binding_rid";
                return response;
            }
            if (!characterIds.insert(characterId).second) {
                response.errorCode = "shared_character_id";
                return response;
            }
            bindings.push_back({ characterId, argSent[sent->second] });
        }
        response.accepted = true;
        response.duplicate = !created;
        response.bindings = std::move(bindings);
        return response;
    }

    // Character IDs are unique in the registration, so one lookup per role decides. The rid
    // must also be the one registered for that character: the game reference the client
    // will act on is the registered one, never one the claim alone names.
    std::string ActionProtocol::matchClaimBindings(const ActionClaim& argClaim, const std::vector<RegisteredBinding>& argRegistered,
        ActionBinding& argActor, ActionBinding& argTarget) {
        const auto find = [&argRegistered](std::uint64_t argCharacterId) {
            return std::find_if(argRegistered.begin(), argRegistered.end(), [argCharacterId](const RegisteredBinding& argEntry) {
                return argEntry.characterId == argCharacterId;
            });
        };
        const auto actor = find(argClaim.request.actorCharacterId);
        if (actor == argRegistered.end() || actor->binding.rid != argClaim.actorRid) {
            return "actor_binding_mismatch";
        }
        const auto target = find(argClaim.request.targetCharacterId);
        if (target == argRegistered.end() || target->binding.rid != argClaim.targetRid) {
            return "target_binding_mismatch";
        }
        argActor = actor->binding;
        argTarget = target->binding;
        return {};
    }

    // Only the exact action and status count; a duplicate of the same report is still an acknowledgement.
    bool ActionProtocol::resultAcknowledged(int argHttpStatus, const std::string& argBody, const std::string& argActionId, bool argCompleted) {
        if (argHttpStatus != 200) {
            return false;
        }
        const auto doc = parseBoundedJson(argBody);
        if (!doc.is_object() || !doc.contains("accepted") || doc["accepted"] != true || !doc.contains("action") || !doc["action"].is_object()) {
            return false;
        }
        const auto* actionId = stringMember(doc["action"], "action_id");
        const auto* status = stringMember(doc["action"], "status");
        return actionId && status && *actionId == argActionId && *status == (argCompleted ? "completed" : "failed");
    }

    // The result route's refusal codes.
    std::string ActionProtocol::resultRefusal(const std::string& argBody) {
        return refusalCode(argBody, { "service_unavailable", "invalid_payload", "invalid_fences", "invalid_result", "unknown_action",
            "action_mismatch", "conflicting_result", "result_fenced" });
    }

    // Load generations only grow within one game process, so a smaller one is refused
    // rather than allowed to reopen an older load's record.
    bool ActionLedger::syncLoad(std::uint32_t argLoadGeneration) {
        if (memberHasLoad && argLoadGeneration < memberLoadGeneration) {
            return false;
        }
        if (!memberHasLoad || argLoadGeneration > memberLoadGeneration) {
            memberEntries.clear();
            memberLoadGeneration = argLoadGeneration;
            memberHasLoad = true;
        }
        return true;
    }

    // A full ledger first reuses entries whose retention has passed. If none can be reused
    // the notification is refused: losing one action is safe, running one twice is not.
    LedgerAdmission ActionLedger::admit(const ActionReady& argReady, std::chrono::steady_clock::time_point argNow) {
        if (!memberHasLoad || argReady.loadGeneration != memberLoadGeneration) {
            return LedgerAdmission::WRONG_LOAD;
        }
        if (memberEntries.find(argReady.actionId) != memberEntries.end()) {
            return LedgerAdmission::ALREADY_SEEN;
        }
        if (memberEntries.size() >= MAX_TRACKED && !reclaimExpired(argNow)) {
            return LedgerAdmission::SATURATED;
        }
        memberEntries.emplace(argReady.actionId, Entry{ EntryState::ADMITTED, argNow + UNCLAIMED_RETENTION });
        return LedgerAdmission::ADMITTED;
    }

    // Only an admitted action may move to claiming, so a second notification or caller cannot claim it again.
    bool ActionLedger::beginClaim(const std::string& argActionId) {
        const auto it = memberEntries.find(argActionId);
        if (it == memberEntries.end() || it->second.state != EntryState::ADMITTED) {
            return false;
        }
        it->second.state = EntryState::CLAIMING;
        return true;
    }

    // A running action is kept until after its local result deadline, and is never reused before then.
    bool ActionLedger::recordClaimed(const std::string& argActionId, std::chrono::steady_clock::time_point argLocalDeadline) {
        const auto it = memberEntries.find(argActionId);
        if (it == memberEntries.end() || it->second.state != EntryState::CLAIMING) {
            return false;
        }
        it->second.state = EntryState::RUNNING;
        it->second.keepUntil = std::max(it->second.keepUntil, argLocalDeadline + DEADLINE_MARGIN);
        return true;
    }

    // The retention only ever grows, so finishing early never shortens the time an ID stays
    // refused. A claim whose response was lost keeps its admission retention, which already
    // outlasts the server's result deadline.
    void ActionLedger::finish(const std::string& argActionId, std::chrono::steady_clock::time_point argNow) {
        const auto it = memberEntries.find(argActionId);
        if (it == memberEntries.end()) {
            return;
        }
        it->second.state = EntryState::FINISHED;
        it->second.keepUntil = std::max(it->second.keepUntil, argNow + DEADLINE_MARGIN);
    }

    // At most MAX_TRACKED entries are scanned. Claiming and running entries are never removed.
    bool ActionLedger::reclaimExpired(std::chrono::steady_clock::time_point argNow) {
        bool removed = false;
        for (auto it = memberEntries.begin(); it != memberEntries.end();) {
            const bool reusable = it->second.state == EntryState::ADMITTED || it->second.state == EntryState::FINISHED;
            if (reusable && argNow >= it->second.keepUntil) {
                it = memberEntries.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        return removed;
    }
}
