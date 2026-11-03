// Implements ChatTurnProtocol: the chat request body and the strict readers of the chat turn, its speeches list,
// its presentation acknowledgement and the refusal and cancel replies. The readers keep the exact order of the
// checks they replaced in ChatWorker. No HTTP, clock or game here.

#include "features/chat/ChatTurnProtocol.h"

#include "core/ApiWire.h"
#include "features/chat/DialogueTurnProtocol.h"
#include "json_http.h"
#include "voice.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <vector>

namespace chim {
    namespace {
        using json = nlohmann::json;
        using api::revisionMember;
        using api::stringMember;

        constexpr auto          REQUEST_PATH = "/api/v1/dialogue/request";
        constexpr auto          NARRATOR_REQUEST_PATH = "/api/v1/dialogue/narrators/request";
        constexpr auto          TURN_SCHEMA = "chim.dialogue_turn/1";
        constexpr auto          NARRATOR_TURN_SCHEMA = "chim.narrator_turn/1";
        constexpr std::uint64_t MAX_REVISION = 9007199254740991ULL;
        constexpr std::uint64_t MAX_LOAD_GENERATION = 4294967295ULL;
        // A progressive speeches list holds at most this many lines.
        constexpr std::size_t MAX_SPEECH_LINES = 8;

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

        // The turn statuses the server can report; any other value means the body is not trusted.
        bool knownTurnStatus(const std::string& argStatus) {
            return argStatus == "capture_pending" || argStatus == "queued" || argStatus == "generating" || argStatus == "ready" ||
                   argStatus == "failed" || argStatus == "cancelled" || argStatus == "replaced" || argStatus == "stale" ||
                   argStatus == "interrupted" || argStatus == "expired";
        }

        // The turn body only if its schema, turn ID, game instance, client, context
        // revision, load generation, target and player text all equal the
        // submission's, and its turn revision equals argKnownRevision (any positive
        // revision while argKnownRevision is 0). Anything else is not this turn.
        std::optional<ChatTurnView> parseTurn(const json& argTurn, const ChatSubmission& argSubmission, std::uint64_t argKnownRevision) {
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
            bool targetMatches = targetRid && *targetRid == formIdHex(argSubmission.targetRid);
            if (argSubmission.narrator) {
                targetMatches = !argTurn.contains("target_rid") && target != argTurn.end() && target->is_object() && target->size() == 3
                    && stringMember(*target, "kind") && *stringMember(*target, "kind") == "narrator"
                    && stringMember(*target, "narrator_id") && *stringMember(*target, "narrator_id") == argSubmission.narrator->id
                    && revisionMember(*target, "revision") == argSubmission.narrator->revision;
            }
            std::uint64_t contextRevision = 0;
            std::uint64_t loadGeneration = 0;
            std::uint64_t expiresIn = 0;
            if (!schema || *schema != (argSubmission.narrator ? NARRATOR_TURN_SCHEMA : TURN_SCHEMA) || !turnId || *turnId != argSubmission.turnId || !instanceId || *instanceId != ctx.instanceId ||
                !clientId || *clientId != ctx.clientId || !targetMatches ||
                !playerText || *playerText != argSubmission.text ||
                !unsignedMember(argTurn, "context_revision", MAX_REVISION, contextRevision) || contextRevision != ctx.revision ||
                !unsignedMember(argTurn, "load_generation", MAX_LOAD_GENERATION, loadGeneration) || loadGeneration != ctx.loadGeneration ||
                !unsignedMember(argTurn, "expires_in_ms", MAX_REVISION, expiresIn)) {
                return std::nullopt;
            }
            ChatTurnView view;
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
            view.expiresIn = std::chrono::milliseconds((std::min)(expiresIn, static_cast<std::uint64_t>(ChatTurnProtocol::TURN_TTL.count())));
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
    }

    // A narrator target never carries a reference ID, so it has its own route.
    const char* ChatTurnProtocol::requestPath(const ChatSubmission& argSubmission) {
        return argSubmission.narrator ? NARRATOR_REQUEST_PATH : REQUEST_PATH;
    }

    // The fences and text of the submission, then the target branch: a narrator with its expected revision, or an
    // actor reference with the requested presentation and, for segmented speech, its speech mode.
    std::string ChatTurnProtocol::requestBody(const ChatSubmission& argSubmission) {
        const auto& ctx = argSubmission.context;
        json request = {
             { "turn_id", argSubmission.turnId },
             { "client_id", ctx.clientId },
             { "game_instance_id", ctx.instanceId },
             { "context_revision", ctx.revision },
             { "load_generation", ctx.loadGeneration },
             { "target_rid", formIdHex(argSubmission.targetRid) },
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
        return dumpJson(request);
    }

    // Only the turn member of an object body is read.
    std::optional<ChatTurnView> ChatTurnProtocol::readEchoedTurn(const std::string& argBody, const ChatSubmission& argSubmission,
        std::uint64_t argKnownRevision) {
        const auto doc = parseBoundedJson(argBody);
        const auto turn = doc.is_object() ? doc.find("turn") : doc.end();
        if (turn == doc.end()) {
            return std::nullopt;
        }
        return parseTurn(*turn, argSubmission, argKnownRevision);
    }

    // The polled body is the turn itself.
    std::optional<ChatTurnView> ChatTurnProtocol::readTurn(const std::string& argBody, const ChatSubmission& argSubmission,
        std::uint64_t argKnownRevision) {
        return parseTurn(parseBoundedJson(argBody), argSubmission, argKnownRevision);
    }

    // A nested error object's code is preferred; a plain error string is the older shape.
    std::string ChatTurnProtocol::refusalCode(const std::string& argBody) {
        const auto doc = parseBoundedJson(argBody);
        if (!doc.is_object()) {
            return {};
        }
        const auto error = doc.find("error");
        if (error != doc.end() && error->is_object()) {
            return safeCode(stringMember(*error, "code"));
        }
        return safeCode(stringMember(doc, "error"));
    }

    // The list must echo this turn as progressive. A role-aware list must extend the accepted role prefix and be
    // complete; a role-aware turn never downgrades to untagged plain speech. Only a ready, complete, non-empty list
    // is read for receipts: a correlated failed line is terminal, missing receipts remain pending and a malformed
    // list confers no outcome.
    bool ChatTurnProtocol::applySpeeches(const std::string& argBody, const ChatSubmission& argSubmission, std::uint64_t argKnownRevision,
        std::optional<ProgressiveNarrationView>& argRoleState, ChatTurnView& argView) {
        const auto list = parseBoundedJson(argBody);
        if (!list.is_object() || !list.contains("turn") || !list.contains("speeches") ||
            !list["speeches"].is_array() || list["speeches"].size() > MAX_SPEECH_LINES ||
            !list.contains("generation_complete") || !list["generation_complete"].is_boolean()) {
            return false;
        }
        const auto confirmed = parseTurn(list["turn"], argSubmission, argKnownRevision);
        if (!confirmed || !confirmed->progressive) {
            return false;
        }
        if (confirmed->roleNarration) {
            auto roles = readProgressiveNarration(argBody, argRoleState ? &*argRoleState : nullptr);
            if (!roles) { return false; }
            argRoleState = std::move(roles);
            argView = *confirmed;
            if (!argRoleState->complete) { return false; }
        } else if (argRoleState) {
            return false;
        }
        if (confirmed->status != "ready" || list["generation_complete"] != true || list["speeches"].empty()) { return false; }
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
            if (!deliveredId || *deliveredId != *speechId || !deliveredTurn || *deliveredTurn != argSubmission.turnId ||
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
        if (validReceipts && !failedReason.empty()) {
            argView.speechStatus = "not_spoken";
            argView.speechReason = failedReason;
        } else if (validReceipts && allSpoken) {
            argView.speechStatus = "spoken";
        }
        return true;
    }

    // The shared presentation check covers acceptance, fences, outcome and reason; the echoed turn must also
    // still be this submission's turn at its accepted revision.
    std::optional<ChatTurnView> ChatTurnProtocol::readPresentationAck(const std::string& argBody, const TurnFences& argFences,
        const std::string& argSentBody, const ChatSubmission& argSubmission) {
        if (!DialogueTurnProtocol::acknowledgesPresentation(argBody, argFences, argSentBody)) {
            return std::nullopt;
        }
        return readEchoedTurn(argBody, argSubmission, argFences.turnRevision);
    }

    // A completed presentation is checked first: it reads expires_in_ms 0.
    std::string ChatTurnProtocol::terminalOutcome(const ChatTurnView& argView, std::string& argDetail) {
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

    // A cancel is confirmed only when cancelled is true and the echoed turn has this ID; a refusal's code is
    // only the top-level error string, as before.
    ChatCancelReply ChatTurnProtocol::readCancelReply(const std::string& argBody, const std::string& argTurnId) {
        ChatCancelReply reply;
        const auto doc = parseBoundedJson(argBody);
        if (!doc.is_object()) {
            return reply;
        }
        const auto  cancelled = doc.find("cancelled");
        const auto  turn = doc.find("turn");
        const auto* turnId = turn != doc.end() && turn->is_object() ? stringMember(*turn, "turn_id") : nullptr;
        reply.confirmed = cancelled != doc.end() && cancelled->is_boolean() && cancelled->get<bool>() && turnId && *turnId == argTurnId;
        if (reply.confirmed) {
            reply.previousStatus = safeCode(stringMember(doc, "previous_status"));
        }
        reply.errorCode = safeCode(stringMember(doc, "error"));
        return reply;
    }
}
