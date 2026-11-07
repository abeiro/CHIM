// Dialogue results. See DialogueResults.h. Field names follow CHEVO's dialogue.result
// (api/v1/dialogue/request.php), as summarised in the project notes on the dialogue flow.

#include "features/dialogue/DialogueResults.h"

#include "core/LoadEpoch.h"
#include "features/context/ContextEvents.h"
#include "features/saves/SaveState.h"
#include "ui/ChatView.h"


#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace chim {
    namespace {
        // A string field, or an empty string when it is missing or not text.
        std::string text(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return {};
            }
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        // A rid ("0001A694") as a FormID; 0 when it is missing or not hexadecimal.
        RE::FormID formId(const std::string& argRid) {
            try {
                return argRid.empty() ? 0 : static_cast<RE::FormID>(std::stoul(argRid, nullptr, 16));
            } catch (const std::exception&) {
                return 0;
            }
        }

        // LLM moods to expression names. Unknown moods leave the face unchanged.
        const std::unordered_map<std::string, std::string> MOOD_EXPRESSIONS = {{"happy", "DialogueHappy"}, {"joy", "DialogueHappy"},
            {"amused", "DialogueHappy"}, {"sad", "DialogueSad"}, {"angry", "DialogueAnger"}, {"anger", "DialogueAnger"}, {"annoyed", "DialogueAnger"},
            {"fear", "DialogueFear"}, {"afraid", "DialogueFear"}, {"scared", "DialogueFear"}, {"surprise", "DialogueSurprise"},
            {"surprised", "DialogueSurprise"}, {"puzzled", "DialoguePuzzled"}, {"confused", "DialoguePuzzled"}, {"disgust", "DialogueDisgusted"},
            {"disgusted", "DialogueDisgusted"}, {"neutral", "MoodNeutral"}};
    }

    void DialogueResults::onMessageAvailable(const nlohmann::json& argFrame) {
        // The message is fetched in order with the other API requests; the server delivers it once.
        if (text(argFrame, "message_type") != "dialogue") {
            return;
        }
        const auto id = argFrame.find("message_id");
        if (id == argFrame.end() || !id->is_number_integer()) {
            spdlog::warn("dialogue_message_ignored reason=no_message_id");
            return;
        }
        const auto messageId = id->get<std::int64_t>();
        // The frame itself carries no session: it is fetched for the game ready now, and dropped while
        // none is. The fetched payload's session_id then tells whether it belongs to that session.
        const auto originEpoch = LoadEpoch::ready();
        if (originEpoch == 0) {
            spdlog::info("dialogue_message_dropped message_id={} reason=game_not_ready", messageId);
            return;
        }
        const auto microphoneEpoch = SpeakerManager::get().microphoneEpoch();
        ApiClient::get().get(
            MESSAGES_PATH + std::to_string(messageId),
            [messageId, microphoneEpoch, originEpoch](const ApiResponse& argResponse) { onMessageFetched(messageId, microphoneEpoch, originEpoch, argResponse); },
            originEpoch);
    }

    void DialogueResults::onMessageFetched(std::int64_t argMessageId, std::uint64_t argMicrophoneEpoch, std::uint64_t argOriginEpoch, const ApiResponse& argResponse) {
        // 409 means pending or already delivered and 404 cancelled; the line is then not spoken. A
        // reply of a game replaced since is dropped without a report.
        if (argResponse.withdrawn || !LoadEpoch::isReady(argOriginEpoch)) {
            spdlog::info("dialogue_message_dropped message_id={} reason=game_replaced", argMessageId);
            return;
        }
        if (argResponse.status != 200 || !argResponse.body.is_object()) {
            spdlog::warn("dialogue_message_unavailable message_id={} status={} answer={}", argMessageId, argResponse.status, argResponse.body.dump());
            return;
        }
        const auto payload = argResponse.body.find("payload");
        if (payload == argResponse.body.end() || text(*payload, "type") != "dialogue.result") {
            spdlog::warn("dialogue_message_ignored message_id={} reason=not_a_dialogue_result", argMessageId);
            return;
        }
        // The server echoes the request's session_id on every result. A result of another session (an
        // earlier load, or a server too old to echo it) is dropped before anything is spoken, shown or
        // reported, since it was asked for by a game that is no longer played.
        const auto sessionId = text(*payload, "session_id");
        if (!LoadEpoch::matches(argOriginEpoch, sessionId)) {
            spdlog::info("dialogue_message_dropped message_id={} reason=other_session session_id={}", argMessageId, sessionId);
            return;
        }
        auto line = toSpeechLine(*payload);
        if (!line) {
            spdlog::warn("dialogue_message_ignored message_id={} reason=no_speaker_or_text", argMessageId);
            return;
        }
        line->messageId = argMessageId;
        line->microphoneEpoch = argMicrophoneEpoch;
        line->originEpoch = argOriginEpoch;
        // Only NPC replies wait to be confirmed: the server stores the player's own line as spoken when
        // the request arrives. result.kind says which is which ("player_line" or "npc_reply"); servers
        // without it are told apart by the speaker (00000014 is the player).
        const auto result = payload->value("result", nlohmann::json::object());
        const auto kind = text(result, "kind");
        const bool isPlayerLine = kind.empty() ? line->speakerId == SpeechLine::PLAYER_ID : kind == "player_line";
        if (!isPlayerLine) {
            line->onEnded = [argMessageId, requestId = line->requestId, chainId = line->chainId, argOriginEpoch, sessionId](SpeechOutcome argOutcome) {
                reportSpoken(argMessageId, requestId, chainId, argOutcome, argOriginEpoch, sessionId);
            };
        }
        line->utteranceId = "message-" + std::to_string(argMessageId);
        // Requests travel in order on the API worker, so a fetch answered after the confirming cancel
        // or request never returns an interrupted reply; only fetches answered before it are dropped.
        if (repliesReleased.load() < repliesHeld.load()) {
            spdlog::info("dialogue_result_dropped message_id={} reason=cancel_unconfirmed", argMessageId);
            if (line->onEnded) {
                line->onEnded(SpeechOutcome::SKIPPED);
            }
            return;
        }
        spdlog::info("dialogue_result_received message_id={} speaker={:08X} audio={}", argMessageId, line->speakerId, line->audioPath);
        // The NPC's answer ends the wait shown in the chat.
        if (!isPlayerLine) {
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([argOriginEpoch, sessionId]() {
                    if (LoadEpoch::matches(argOriginEpoch, sessionId)) {
                        ChatView::setStatus({});
                    }
                });
            }
        }
        SpeakerManager::get().say(std::move(*line));
    }

    void DialogueResults::releaseOlderReplies(std::uint64_t argTicket) {
        // Only ever raised: an older confirmation arriving late never lowers a newer one.
        auto released = repliesReleased.load();
        while (released < argTicket && !repliesReleased.compare_exchange_weak(released, argTicket)) {
        }
    }

    void DialogueResults::reportSpoken(std::int64_t argMessageId, const std::string& argRequestId, const std::string& argChainId, SpeechOutcome argOutcome,
        std::uint64_t argOriginEpoch, const std::string& argSessionId) {
        // Speaker thread: the playthrough and the game time are read on the game thread, then the
        // request is queued like any other. A report of a replaced game or session never borrows the
        // new one.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return;
        }
        const char* status = argOutcome == SpeechOutcome::SPOKEN ? "spoken" : argOutcome == SpeechOutcome::INTERRUPTED ? "interrupted" : "skipped";
        tasks->AddTask([argMessageId, argRequestId, argChainId, status, argOriginEpoch, argSessionId]() {
            if (!LoadEpoch::matches(argOriginEpoch, argSessionId)) {
                spdlog::info("dialogue_spoken_dropped message_id={} reason=game_replaced", argMessageId);
                return;
            }
            nlohmann::json body = {{"type", "dialogue.spoken"}, {"playthrough_id", SaveState::playthroughId()}, {"session_id", argSessionId}, {"message_id", argMessageId},
                {"request_id", argRequestId}, {"chain_id", argChainId}, {"status", status}, {"gamets", SaveState::currentGamets()},
                {"gametm", ContextEvents::currentGametm()}};
            const auto onAnswer = [argMessageId, status](const ApiResponse& argResponse) {
                if (argResponse.withdrawn) {
                    return;
                }
                if (argResponse.status == 200) {
                    spdlog::info("dialogue_spoken_recorded message_id={} status={}", argMessageId, status);
                } else {
                    spdlog::warn("dialogue_spoken_failed message_id={} status={} http_status={} answer={}", argMessageId, status, argResponse.status,
                        argResponse.body.dump());
                }
            };
            ApiClient::get().post(SPOKEN_PATH, std::move(body), onAnswer, argOriginEpoch);
        });
    }

    std::optional<SpeechLine> DialogueResults::toSpeechLine(const nlohmann::json& argPayload) {
        // result.speech holds what to say; the speaker comes from result.speaker_rid (or result.speaker.rid).
        const auto result = argPayload.find("result");
        if (result == argPayload.end() || !result->is_object()) {
            return std::nullopt;
        }
        const auto  speech = result->value("speech", nlohmann::json::object());
        auto        speakerRid = text(*result, "speaker_rid");
        if (speakerRid.empty()) {
            speakerRid = text(result->value("speaker", nlohmann::json::object()), "rid");
        }
        SpeechLine line;
        line.speakerId = formId(speakerRid);
        line.text = text(speech, "text");
        line.subtitle = text(speech, "subtitle");
        if (line.speakerId == 0 || (line.text.empty() && line.subtitle.empty())) {
            return std::nullopt;
        }
        if (line.text.empty()) {
            line.text = line.subtitle;
        }
        auto listenerRid = text(speech, "listener_rid");
        if (listenerRid.empty()) {
            listenerRid = text(result->value("listener", nlohmann::json::object()), "rid");
        }
        line.listenerId = formId(listenerRid);
        line.audioPath = audioFile(*result);
        line.requireAudio = result->value("requires_audio", nlohmann::json(false)) == true;
        line.expression = expressionFor(text(speech, "mood"));
        line.requestId = text(argPayload, "origin_request_id");
        line.chainId = text(argPayload, "chain_id");
        return line;
    }

    std::string DialogueResults::audioFile(const nlohmann::json& argResult) {
        // audio_file is the cache key (the file name); audio.path is the server's own absolute path,
        // of which only the part below cache/audio/ is meaningful to the plugin.
        auto file = text(argResult.value("speech", nlohmann::json::object()), "audio_file");
        if (!file.empty()) {
            return file;
        }
        auto       path = text(argResult.value("audio", nlohmann::json::object()), "path");
        std::replace(path.begin(), path.end(), '\\', '/');
        const auto marker = std::string("cache/audio/");
        const auto found = path.rfind(marker);
        return found == std::string::npos ? std::string() : path.substr(found + marker.size());
    }

    std::string DialogueResults::expressionFor(const std::string& argMood) {
        // Exact expression names (DialogueHappy, MoodSad...) are kept as they are.
        std::string lower;
        for (const auto character : argMood) {
            lower += static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        }
        if (const auto found = MOOD_EXPRESSIONS.find(lower); found != MOOD_EXPRESSIONS.end()) {
            return found->second;
        }
        return argMood;
    }
}
