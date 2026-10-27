// Implements DialogueTurnProtocol: the strict chim.dialogue_turn/1 readers and the snapshot, presentation and
// cancel bodies RequestHandler sends. Each reader keeps the exact order of the checks it replaces, so the
// first failure, and therefore the logged reason and any owed outcome, is unchanged. No HTTP, game or clock here.

#include "features/chat/DialogueTurnProtocol.h"

#include "chat.h"
#include "core/ApiWire.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace chim {
    namespace {
        using json = nlohmann::json;
        using api::expiryMember;
        using api::revisionMember;
        using api::stringMember;
        using api::uint32Member;

        constexpr auto        TURN_SCHEMA = "chim.dialogue_turn/1";
        constexpr std::size_t MAX_REPLY_BYTES = 2048;
        constexpr std::size_t MAX_NAME_BYTES = 1024;
        // A progressive list holds at most this many lines and this much line text.
        constexpr std::size_t MAX_SEGMENT_LINES = 8;
        constexpr std::size_t MAX_SEGMENT_TEXT_BYTES = 1600;
        constexpr std::size_t MAX_SEGMENT_TEXT_CHARACTERS = 400;

        // A game instance ID is exactly 32 lowercase hex characters.
        bool validInstanceId(const std::string& argId) {
            return argId.size() == 32 && std::all_of(argId.begin(), argId.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            });
        }

        // Canonical 8 uppercase hex digits, not a dynamic FF reference.
        bool parseRid(const std::string& argText, std::uint32_t& argOut) {
            if (argText.size() != 8 || !std::all_of(argText.begin(), argText.end(), [](char c) {
                    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
                })) {
                return false;
            }
            argOut = static_cast<std::uint32_t>(std::stoul(argText, nullptr, 16));
            return (argOut >> 24) != 0xFF;
        }

        // A plugin-local form ID as the server sends it: exactly 6 uppercase hex digits.
        bool validLocalHex(const std::string& argText) {
            return argText.size() == 6 && std::all_of(argText.begin(), argText.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); });
        }

        // The low 24 bits of a plugin-local form ID as 6 uppercase hex digits.
        std::string localIdHex(std::uint32_t argId) {
            char buffer[7]{};
            std::snprintf(buffer, sizeof(buffer), "%06X", argId & 0xFFFFFF);
            return buffer;
        }

        // The echoed turn of a 200 that accepted a submission for this turn ID
        // with the submitted fences, or nullptr.
        const json* acceptedTurn(const json& argAck, const TurnFences& argFences) {
            if (!argAck.is_object()) {
                return nullptr;
            }
            const auto accepted = argAck.find("accepted");
            if (accepted == argAck.end() || *accepted != true) {
                return nullptr;
            }
            const auto turn = argAck.find("turn");
            if (turn == argAck.end() || !turn->is_object()) {
                return nullptr;
            }
            const auto* turnId = stringMember(*turn, "turn_id");
            const auto* instanceId = stringMember(*turn, "game_instance_id");
            const bool  matches = turnId && instanceId && *turnId == argFences.turnId && *instanceId == argFences.instanceId &&
                                 revisionMember(*turn, "context_revision") == argFences.contextRevision &&
                                 revisionMember(*turn, "turn_revision") == argFences.turnRevision;
            return matches ? &*turn : nullptr;
        }

        // A progressive turn must be this exact segmented turn, for this client, in the load the sequence started
        // in and that is still current. A present but non-string field throws, as before, and ends the sequence.
        bool matchesSegmentTurn(const json& argTurn, const SegmentIdentity& argIdentity) {
            const auto&   fences = argIdentity.fences;
            std::uint32_t generation = 0;
            return argTurn.is_object() && argTurn.value("schema", std::string()) == TURN_SCHEMA &&
                argTurn.value("turn_id", std::string()) == fences.turnId &&
                argTurn.value("client_id", std::string()) == argIdentity.clientId &&
                argTurn.value("game_instance_id", std::string()) == fences.instanceId &&
                argTurn.value("speech_mode", std::string()) == "segments_v1" &&
                revisionMember(argTurn, "context_revision") == fences.contextRevision &&
                revisionMember(argTurn, "turn_revision") == fences.turnRevision &&
                uint32Member(argTurn, "load_generation", generation) && generation == argIdentity.sequenceLoadGeneration &&
                generation == argIdentity.currentLoadGeneration;
        }
    }

    // Turn and request routes are joined below the configured prefix by ApiClient.
    std::string DialogueTurnProtocol::turnPath(const std::string& argTurnId) {
        return "/api/v1/dialogue/turns/" + argTurnId;
    }

    // Requires a valid turn ID, game instance ID and both revisions; the phase is copied only when it is a string.
    bool DialogueTurnProtocol::readNotice(const json& argData, TurnNotice& argOut) {
        const auto& data = argData;
        if (!data.is_object()) {
            return false;
        }
        argOut = {};
        const auto* event = stringMember(data, "event");
        const auto* turnId = stringMember(data, "turn_id");
        const auto* instanceId = stringMember(data, "game_instance_id");
        argOut.cancel = event && *event == "dialogue.cancel";
        argOut.fences.contextRevision = revisionMember(data, "context_revision");
        argOut.fences.turnRevision = revisionMember(data, "turn_revision");
        if (!turnId || !validRequestId(*turnId) || !instanceId || !validInstanceId(*instanceId) || argOut.fences.contextRevision == 0 ||
            argOut.fences.turnRevision == 0) {
            return false;
        }
        argOut.fences.turnId = *turnId;
        argOut.fences.instanceId = *instanceId;
        if (const auto* phase = stringMember(data, "phase")) {
            argOut.phase = *phase;
        }
        return true;
    }

    // Envelope, fences, owner, capture_pending status, target RID and expiry, in that order.
    std::string DialogueTurnProtocol::readCaptureTurn(const std::string& argBody, const TurnFences& argFences, const std::string& argClientId,
        CaptureTurn& argOut) {
        const auto doc = parseBoundedJson(argBody);
        if (!doc.is_object()) {
            return "malformed_json";
        }
        const auto* schema = stringMember(doc, "schema");
        const auto* turnId = stringMember(doc, "turn_id");
        const auto* status = stringMember(doc, "status");
        const auto* instanceId = stringMember(doc, "game_instance_id");
        const auto* target = stringMember(doc, "client_id");
        const auto* ridText = stringMember(doc, "target_rid");
        if (!schema || *schema != TURN_SCHEMA || !turnId || *turnId != argFences.turnId || !status || !instanceId || !target || !ridText) {
            return "malformed_envelope";
        }
        if (*instanceId != argFences.instanceId || revisionMember(doc, "context_revision") != argFences.contextRevision ||
            revisionMember(doc, "turn_revision") != argFences.turnRevision) {
            return "fence_mismatch";
        }
        if (argClientId.empty() || *target != argClientId) {
            return "wrong_target";
        }
        if (*status != "capture_pending") {
            return "not_capture_pending status=" + escapeControls(*status);
        }
        if (!parseRid(*ridText, argOut.rid)) {
            return "invalid_target_rid";
        }
        argOut.expiresMs = expiryMember(doc);
        if (argOut.expiresMs < 0) {
            return "invalid_expiry";
        }
        const auto* mode = stringMember(doc, "speech_mode");
        argOut.segmented = mode && *mode == "segments_v1";
        return {};
    }

    // The server compares plugin names case-insensitively, so the activation list sends them lowercased.
    std::string DialogueTurnProtocol::activationActors(const DialogueSnapshot& argSnapshot) {
        auto plugin = argSnapshot.provenance.plugin;
        std::transform(plugin.begin(), plugin.end(), plugin.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const json actors = json::array({{{"rid", formIdHex(argSnapshot.rid)}, {"plugin", plugin},
            {"local_form_id", localIdHex(argSnapshot.provenance.localFormId)}}});
        return dumpJson(actors);
    }

    // A captured snapshot carries the target, player and location; any capture error is sent as a failed result.
    TurnReport DialogueTurnProtocol::snapshotReport(const std::string& argClientId, const TurnFences& argFences, const SnapshotOutcome& argOutcome) {
        json body = {
            { "client_id", argClientId },
            { "game_instance_id", argFences.instanceId },
            { "context_revision", argFences.contextRevision },
            { "turn_revision", argFences.turnRevision },
        };
        std::string summary = fenceFields(argFences);
        if (argOutcome.errorCode.empty()) {
            const auto& s = argOutcome.snapshot;
            body["status"] = "captured";
            body["snapshot"] = {
                { "target", {
                                { "rid", formIdHex(s.rid) },
                                { "plugin", s.provenance.plugin },
                                { "local_form_id", localIdHex(s.provenance.localFormId) },
                                { "name", optionalText(s.name) },
                                { "race", optionalText(s.race) },
                                { "sex", optionalText(s.sex) },
                                { "distance", std::isfinite(s.distance) ? s.distance : 0.0f },
                            } },
                { "player", { { "name", optionalText(s.playerName) } } },
                { "location", {
                                  { "cell", { { "id", formIdHex(s.cell.id) }, { "name", optionalText(s.cell.name) }, { "interior", s.interior } } },
                                  { "location", s.location ? formJson(*s.location) : json(nullptr) },
                              } },
            };
            // Optional: absent (as in S6 snapshots) unless a valid editor ID was read.
            if (s.voiceType && validVoiceType(*s.voiceType)) {
                body["snapshot"]["target"]["voice_type"] = *s.voiceType;
            }
            body["snapshot"]["crosshair_target"] = nullptr;
            if (s.crosshairTarget) {
                const auto& crosshair = *s.crosshairTarget;
                body["snapshot"]["crosshair_target"] = {
                    { "rid", formIdHex(crosshair.rid) }, { "name", optionalText(crosshair.name) }, { "form_type", crosshair.formType },
                };
            }
            summary += " status=captured plugin=" + escapeControls(s.provenance.plugin) + " local_form_id=" + localIdHex(s.provenance.localFormId);
        } else {
            body["status"] = "failed";
            body["error"] = { { "code", argOutcome.errorCode }, { "message", argOutcome.errorMessage } };
            summary += " status=failed error_code=" + argOutcome.errorCode;
        }
        return { "/api/v1/game/dialogue/turns/" + argFences.turnId + "/snapshot", dumpJson(body), summary };
    }

    // Compares the echoed client and the stored snapshot (captured) or error (failed) with the sent body as parsed JSON.
    bool DialogueTurnProtocol::acknowledgesSnapshot(const std::string& argAck, const TurnFences& argFences, const std::string& argSent) {
        const auto ack = parseBoundedJson(argAck);
        const auto submitted = parseBoundedJson(argSent);
        const auto* turn = acceptedTurn(ack, argFences);
        if (!turn || !submitted.is_object()) {
            return false;
        }
        const auto* clientId = stringMember(*turn, "client_id");
        const auto* submittedClient = stringMember(submitted, "client_id");
        const auto* submittedStatus = stringMember(submitted, "status");
        if (!clientId || !submittedClient || !submittedStatus || *clientId != *submittedClient) {
            return false;
        }
        const char* outcomeKey = *submittedStatus == "captured" ? "snapshot" : "error";
        const auto  stored = turn->find(outcomeKey);
        const auto  sent = submitted.find(outcomeKey);
        return stored != turn->end() && sent != submitted.end() && *stored == *sent;
    }

    // Reads, in order: segmented mode, envelope, fences, an already stored outcome, ready status, the reply,
    // presentation format and tagged display, and expiry. The speech checks follow in readReplySpeech.
    ReplyTurn DialogueTurnProtocol::readReplyTurn(const std::string& argBody, const TurnFences& argFences) {
        ReplyTurn result;
        result.doc = parseBoundedJson(argBody);
        const auto& doc = result.doc;
        const auto* mode = doc.is_object() ? stringMember(doc, "speech_mode") : nullptr;
        if (mode && *mode == "segments_v1") {
            result.segmented = true;
            return result;
        }
        if (!doc.is_object()) {
            result.rejection = "malformed_json";
            return result;
        }
        const auto* schema = stringMember(doc, "schema");
        const auto* turnId = stringMember(doc, "turn_id");
        const auto* status = stringMember(doc, "status");
        const auto* instanceId = stringMember(doc, "game_instance_id");
        const auto* ridText = stringMember(doc, "target_rid");
        if (!schema || *schema != TURN_SCHEMA || !turnId || *turnId != argFences.turnId || !status || !instanceId || !ridText) {
            result.rejection = "malformed_envelope";
            return result;
        }
        if (*instanceId != argFences.instanceId || revisionMember(doc, "context_revision") != argFences.contextRevision ||
            revisionMember(doc, "turn_revision") != argFences.turnRevision) {
            result.rejection = "fence_mismatch";
            return result;
        }
        const auto stored = doc.find("presentation");
        if (stored != doc.end() && !stored->is_null()) {
            // The server already holds an outcome the caller's ledger does not: never present or report again.
            result.rejection = "presentation_already_recorded";
            return result;
        }
        const auto reply = doc.find("reply");
        const bool hasReply = reply != doc.end() && reply->is_object();
        if (*status != "ready") {
            result.rejection = "not_ready status=" + escapeControls(*status);
            if (hasReply) {
                result.notPresentedReason = "EXPIRED";
                if (*status == "cancelled") {
                    result.notPresentedReason = "CANCELLED";
                } else if (*status == "replaced") {
                    result.notPresentedReason = "TURN_SUPERSEDED";
                } else if (*status == "stale") {
                    result.notPresentedReason = "CONTEXT_CHANGED";
                }
            }
            return result;
        }
        const auto* speaker = hasReply ? stringMember(*reply, "speaker_name") : nullptr;
        const auto* text = hasReply ? stringMember(*reply, "text") : nullptr;
        const auto  targetIt = doc.find("target");
        const bool  hasTarget = targetIt != doc.end() && targetIt->is_object();
        const auto* plugin = hasTarget ? stringMember(*targetIt, "plugin") : nullptr;
        const auto* localHex = hasTarget ? stringMember(*targetIt, "local_form_id") : nullptr;
        if (!speaker || !text || speaker->empty() || text->empty() || speaker->size() > MAX_NAME_BYTES || text->size() > MAX_REPLY_BYTES ||
            !plugin || plugin->empty() || !localHex || !validLocalHex(*localHex) || !parseRid(*ridText, result.rid)) {
            result.rejection = "malformed_reply";
            return result;
        }
        const auto format = doc.find("presentation_format");
        const auto segments = reply->find("segments");
        result.voicedNarration = format != doc.end() && format->is_string() && *format == "narration_voice_v1";
        result.narration = result.voicedNarration || (format != doc.end() && format->is_string() && *format == "narration_text_v1");
        const auto requestedFormat = doc.find("requested_presentation_format");
        const auto speechMode = doc.find("speech_mode");
        if (result.voicedNarration && (requestedFormat == doc.end() || !requestedFormat->is_string() || *requestedFormat != "narration_voice_v1"
            || (speechMode != doc.end() && (!speechMode->is_string() || *speechMode != "single")))) {
            result.rejection = "invalid_narration_audio";
            return result;
        }
        if (format != doc.end() && (!format->is_string() || (*format != "plain" && !result.narration))) {
            result.rejection = "invalid_presentation_format";
            return result;
        }
        if (result.narration != (segments != reply->end())) {
            result.rejection = "invalid_narration_display";
            return result;
        }
        if (result.narration) {
            auto checked = readNarrationDisplay(dumpJson(*segments), *text);
            if (!checked) {
                result.rejection = "invalid_narration_display";
                return result;
            }
            result.segments = std::move(*checked);
        }
        result.expiresMs = expiryMember(doc);
        if (result.expiresMs < 0) {
            result.rejection = "invalid_expiry";
        }
        return result;
    }

    // S7: a reply with reply.speech is also spoken. Its metadata, owner and load are checked here, before
    // anything is presented or downloaded. readReplyTurn already validated every member read with at().
    void DialogueTurnProtocol::readReplySpeech(ReplyTurn& argTurn, const TurnFences& argFences, const std::string& argClientId) {
        const auto& doc = argTurn.doc;
        const auto& reply = doc.at("reply");
        const auto& target = doc.at("target");
        argTurn.speaker = reply.at("speaker_name").get_ref<const std::string&>();
        argTurn.text = reply.at("text").get_ref<const std::string&>();
        argTurn.expected = { target.at("plugin").get_ref<const std::string&>(),
            static_cast<std::uint32_t>(std::stoul(target.at("local_form_id").get_ref<const std::string&>(), nullptr, 16)) };

        const auto speechIt = reply.find("speech");
        if (argTurn.voicedNarration && (speechIt == reply.end() || speechIt->is_null())) {
            argTurn.speechRejection = "missing_narration_audio";
            return;
        }
        if (speechIt == reply.end() || speechIt->is_null()) {
            return;
        }
        VoiceJob job;
        if (!readSpeechMeta(*speechIt, job.speech, argTurn.voicedNarration)) {
            argTurn.speechRejection = "malformed_speech";
            return;
        }
        const auto delivery = doc.find("speech_delivery");
        if (delivery != doc.end() && !delivery->is_null()) {
            argTurn.speechRejection = "speech_already_recorded";
            return;
        }
        const auto*   owner = stringMember(doc, "client_id");
        std::uint32_t loadGeneration = 0;
        if (!owner || argClientId.empty() || *owner != argClientId) {
            argTurn.speechRejection = "wrong_target";
            return;
        }
        if (!uint32Member(doc, "load_generation", loadGeneration)) {
            argTurn.speechRejection = "malformed_speech";
            return;
        }
        job.fences = argFences;
        job.clientId = *owner;
        job.loadGeneration = loadGeneration;
        job.rid = argTurn.rid;
        job.provenance = argTurn.expected;
        // Plain and text-only narration audio is the validated dialogue projection, so unvoiced asides
        // never disqualify it. Voiced narration speaks every ordered role and is eligible only as all dialogue.
        if (argTurn.voicedNarration) {
            std::string spoken;
            for (const auto& segment : argTurn.segments) {
                if (!spoken.empty()) { spoken += ' '; }
                spoken += segment.text;
            }
            argTurn.spokenTextFits = job.setSpokenText(std::move(spoken), allDialogue(argTurn.segments, 0, argTurn.segments.size()));
        } else {
            argTurn.spokenTextFits = job.setSpokenText(argTurn.text, true);
        }
        argTurn.voice = std::move(job);
    }

    // The reason is sent only for not_presented.
    TurnReport DialogueTurnProtocol::presentationReport(const TurnFences& argFences, bool argPresented, const std::string& argReason) {
        json body = {
            { "game_instance_id", argFences.instanceId },
            { "context_revision", argFences.contextRevision },
            { "turn_revision", argFences.turnRevision },
            { "outcome", argPresented ? "presented" : "not_presented" },
        };
        if (!argPresented) {
            body["reason"] = argReason;
        }
        const auto summary = fenceFields(argFences) + " outcome=" + (argPresented ? "presented" : "not_presented") +
                             (argPresented ? "" : " reason=" + argReason);
        return { "/api/v1/game/dialogue/turns/" + argFences.turnId + "/presentation", dumpJson(body), summary };
    }

    // Compares the stored presentation outcome and reason with the sent body as parsed JSON.
    bool DialogueTurnProtocol::acknowledgesPresentation(const std::string& argAck, const TurnFences& argFences, const std::string& argSent) {
        const auto ack = parseBoundedJson(argAck);
        const auto submitted = parseBoundedJson(argSent);
        const auto* turn = acceptedTurn(ack, argFences);
        if (!turn || !submitted.is_object()) {
            return false;
        }
        const auto presentation = turn->find("presentation");
        const auto sentOutcome = submitted.find("outcome");
        if (presentation == turn->end() || !presentation->is_object() || sentOutcome == submitted.end()) {
            return false;
        }
        const auto storedOutcome = presentation->find("outcome");
        const auto storedReason = presentation->find("reason");
        const auto sentReason = submitted.find("reason");
        const json expectedReason = sentReason != submitted.end() ? *sentReason : json(nullptr);
        return storedOutcome != presentation->end() && *storedOutcome == *sentOutcome && storedReason != presentation->end() &&
               *storedReason == expectedReason;
    }

    // Only generating and ready turns can carry lines; queued and capturing turns are polled again.
    SegmentTurnState DialogueTurnProtocol::readSegmentTurn(const std::string& argBody, const SegmentIdentity& argIdentity) {
        const auto turn = parseBoundedJson(argBody);
        if (!matchesSegmentTurn(turn, argIdentity)) {
            return SegmentTurnState::MISMATCH;
        }
        const auto status = turn.value("status", std::string());
        if (status == "queued" || status == "capture_pending") {
            return SegmentTurnState::WAITING;
        }
        if (status != "generating" && status != "ready") {
            return SegmentTurnState::ENDED;
        }
        return SegmentTurnState::ACTIVE;
    }

    // Validates the whole list in the established order: shape and identity, role format, completion, every line
    // and its receipt, the accepted line prefix, and the frozen target. Retrieval is never acknowledgement.
    SegmentList DialogueTurnProtocol::readSegmentList(const std::string& argBody, const SegmentIdentity& argIdentity, const std::string& argFormat,
        const ProgressiveNarrationView* argRoles, const std::vector<std::string>& argLines, const std::string& argTarget) {
        SegmentList result;
        const auto  list = parseBoundedJson(argBody);
        if (!list.is_object() || !list.contains("turn") || !matchesSegmentTurn(list["turn"], argIdentity) ||
            !list.contains("generation_complete") || !list["generation_complete"].is_boolean() ||
            !list.contains("speeches") || !list["speeches"].is_array() || list["speeches"].size() > MAX_SEGMENT_LINES) {
            result.endReason = "playback_failed";
            return result;
        }
        const auto& turn = list["turn"];
        // Paired roles retain one immutable reader state and one output owner through the final display observation.
        const auto roleFormat = turn.find("presentation_format");
        const auto capability = turn.find("requested_presentation_format");
        const bool invalidCapability = capability != turn.end() && (!capability->is_string()
            || (*capability != "narration_text_v1" && *capability != "narration_voice_v1") || roleFormat == turn.end());
        const auto& lines = list["speeches"];
        const bool tagged = std::any_of(lines.begin(), lines.end(), [](const json& line) {
            return line.is_object() && (line.contains("segments") || line.contains("display_start")
                || (line.contains("content") && line["content"] == "ordered_segments"));
        });
        if (tagged || invalidCapability || (roleFormat != turn.end() && *roleFormat != "plain")) {
            result.roles = readProgressiveNarration(argBody, argRoles);
            if (!result.roles || !isChatTurn(argIdentity.fences.turnId)) {
                result.endReason = "invalid_audio";
                return result;
            }
        }
        result.format = result.roles ? result.roles->format : std::string("plain");
        if (!argFormat.empty() && argFormat != result.format) {
            result.endReason = "invalid_audio";
            return result;
        }
        result.complete = list["generation_complete"].get<bool>();
        if (turn.value("status", std::string()) != (result.complete ? "ready" : "generating")) {
            result.endReason = "playback_failed";
            return result;
        }
        std::size_t textBytes = 0;
        std::size_t textCharacters = 0;
        for (const auto& line : lines) {
            if (!line.is_object() || !line.contains("text") || !line["text"].is_string() || !line.contains("delivery")) {
                result.endReason = "invalid_audio";
                return result;
            }
            auto audio = line;
            audio["content_type"] = "audio/wav"; // segments_v1 defines PCM WAV; bytes are independently checked before playing
            SegmentLine entry;
            entry.text = line["text"].get<std::string>();
            textBytes += entry.text.size();
            textCharacters += static_cast<std::size_t>(std::count_if(entry.text.begin(), entry.text.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; }));
            if (!readSpeechMeta(audio, entry.meta, result.roles.has_value()) || !validChatText(entry.text) || textBytes > MAX_SEGMENT_TEXT_BYTES ||
                textCharacters > MAX_SEGMENT_TEXT_CHARACTERS ||
                std::any_of(result.lines.begin(), result.lines.end(),
                    [&](const SegmentLine& argLine) { return argLine.meta.speechId == entry.meta.speechId; })) {
                result.endReason = "invalid_audio";
                return result;
            }
            if (!line["delivery"].is_null()) {
                const auto& receipt = line["delivery"];
                if (!receipt.is_object() || receipt.value("speech_id", std::string()) != entry.meta.speechId ||
                    receipt.value("turn_id", std::string()) != argIdentity.fences.turnId) {
                    result.endReason = "playback_failed";
                    return result;
                }
                entry.delivery = receipt.value("status", std::string());
                if (entry.delivery != "spoken" && entry.delivery != "not_spoken") {
                    result.endReason = "playback_failed";
                    return result;
                }
                if (const auto* reason = stringMember(receipt, "reason")) {
                    entry.deliveryReason = *reason;
                }
            }
            if (result.roles) {
                // The role reader already required an integer display_start and a segments array on every line.
                entry.displayStart = line["display_start"].get<std::size_t>();
                entry.segmentCount = line["segments"].size();
            }
            audio.erase("delivery");
            result.descriptions.push_back(dumpJson(audio));
            result.lines.push_back(std::move(entry));
        }
        if (result.descriptions.size() < argLines.size() || !std::equal(argLines.begin(), argLines.end(), result.descriptions.begin()) ||
            (result.complete && lines.empty())) {
            result.endReason = "playback_failed";
            return result;
        }
        const auto  target = turn.find("target");
        const auto* ridText = stringMember(turn, "target_rid");
        const auto* plugin = target != turn.end() && target->is_object() ? stringMember(*target, "plugin") : nullptr;
        const auto* local = plugin ? stringMember(*target, "local_form_id") : nullptr;
        const auto* speaker = plugin ? stringMember(*target, "name") : nullptr;
        if (!ridText || !parseRid(*ridText, result.rid) || !plugin || plugin->empty() || !local || !validLocalHex(*local) ||
            !speaker || speaker->empty() || speaker->size() > MAX_NAME_BYTES) {
            result.endReason = "target_unavailable";
            return result;
        }
        result.target = dumpJson(json{ { "rid", *ridText }, { "target", *target } });
        if (!argTarget.empty() && argTarget != result.target) {
            result.endReason = "target_unavailable";
            return result;
        }
        result.provenance = { *plugin, static_cast<std::uint32_t>(std::stoul(*local, nullptr, 16)) };
        result.speaker = *speaker;
        result.expiresMs = expiryMember(turn);
        return result;
    }

    // Rebuilds the final list from the stored turn and the same speeches, then requires a presented display with a time.
    bool DialogueTurnProtocol::confirmsFinalDisplay(const std::string& argStoredBody, const SegmentIdentity& argIdentity, const std::string& argListBody,
        const ProgressiveNarrationView& argRoles) {
        const auto observed = parseBoundedJson(argStoredBody);
        if (!matchesSegmentTurn(observed, argIdentity) || observed.value("status", std::string()) != "ready") {
            return false;
        }
        // The caller already validated this list, but a missing speeches member still fails closed instead of being read.
        const auto list = parseBoundedJson(argListBody);
        const auto speeches = list.find("speeches");
        if (speeches == list.end() || !speeches->is_array()) {
            return false;
        }
        const auto confirmed = readProgressiveNarration(
            dumpJson(json{ { "turn", observed }, { "generation_complete", true }, { "speeches", *speeches } }), &argRoles);
        const auto display = observed.find("presentation");
        return confirmed && display != observed.end() && display->is_object()
            && display->value("outcome", std::string()) == "presented" && display->contains("reason") && (*display)["reason"].is_null()
            && display->contains("at") && (*display)["at"].is_string() && !(*display)["at"].get_ref<const std::string&>().empty();
    }

    // The acknowledgement echoes the whole turn, so callers read it with the turn limit.
    std::string DialogueTurnProtocol::cancelBody(const TurnFences& argFences, const std::string& argClientId, std::uint32_t argLoadGeneration) {
        return dumpJson({
            { "turn_id", argFences.turnId }, { "client_id", argClientId },
            { "game_instance_id", argFences.instanceId }, { "context_revision", argFences.contextRevision },
            { "load_generation", argLoadGeneration }
        });
    }

    // Both incremental and final displays use a full prefix containing dialogue, never an aside-only reply.
    std::string DialogueTurnProtocol::dialogueProjection(const std::vector<DisplaySegment>& argSegments) {
        std::string result;
        for (const auto& role : argSegments) {
            if (role.kind == "dialogue") {
                if (!result.empty()) { result += ' '; }
                result += role.text;
            }
        }
        return result;
    }

    // Callers keep argEnd within the segments.
    bool DialogueTurnProtocol::allDialogue(const std::vector<DisplaySegment>& argSegments, std::size_t argBegin, std::size_t argEnd) {
        return std::all_of(argSegments.begin() + static_cast<std::ptrdiff_t>(argBegin), argSegments.begin() + static_cast<std::ptrdiff_t>(argEnd),
            [](const DisplaySegment& argSegment) { return argSegment.kind == "dialogue"; });
    }

    // Formats all 32 bits, unlike the 24-bit plugin-local ID in the activation list.
    std::string formIdHex(std::uint32_t argId) {
        char buffer[9]{};
        std::snprintf(buffer, sizeof(buffer), "%08X", argId);
        return buffer;
    }

    // Only the name is optional; the ID is always sent.
    json formJson(const FormRef& argForm) {
        return { { "id", formIdHex(argForm.id) }, { "name", argForm.name ? json(*argForm.name) : json(nullptr) } };
    }

    // An absent game string is sent as JSON null, never as an empty string.
    json optionalText(const std::optional<std::string>& argText) {
        return argText ? json(*argText) : json(nullptr);
    }

    // Turn ID and both revisions, in the order every turn log line uses.
    std::string fenceFields(const TurnFences& argFences) {
        return "turn_id=" + argFences.turnId + " turn_revision=" + std::to_string(argFences.turnRevision) +
               " context_revision=" + std::to_string(argFences.contextRevision);
    }
}
