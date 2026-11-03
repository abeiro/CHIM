// Receives the server's AI dialogue replies: a "message_available" WebSocket frame announces a
// dialogue message, which is fetched once from GET /api/v1/messages/{id}; its dialogue.result
// becomes a SpeechLine for SpeakerManager.

#pragma once

#include "features/speech/SpeakerManager.h"
#include "net/ApiClient.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace chim {
    // Turns dialogue.result messages into spoken lines. Runs on the socket and API worker threads
    // only; it never touches game objects.
    class DialogueResults {
    public:
        static constexpr auto MESSAGES_PATH = "/api/v1/messages/";
        static constexpr auto SPOKEN_PATH = "/api/v1/dialogue/spoken";

        // A message_available frame (socket thread). Dialogue messages are fetched; others are ignored.
        static void onMessageAvailable(const nlohmann::json& argFrame);

        // Builds the line to speak from a dialogue.result payload, or nothing when it has no speaker or
        // no text. Public so the mapping can be checked on its own.
        static std::optional<SpeechLine> toSpeechLine(const nlohmann::json& argPayload);

    private:
        // Tells the server how a reply ended (spoken, interrupted or skipped), so its context marks the
        // NPC line spoken or drops it. Called on the speaker's worker thread.
        static void reportSpoken(std::int64_t argMessageId, const std::string& argRequestId, const std::string& argChainId, SpeechOutcome argOutcome);

        // API worker: the answer to GET /api/v1/messages/{id}.
        static void onMessageFetched(std::int64_t argMessageId, const ApiResponse& argResponse);

        // The audio file name under /cache/audio/: speech.audio_file, or the part of audio.path after
        // "cache/audio/" (the server sends an absolute path on its own disk).
        static std::string audioFile(const nlohmann::json& argResult);

        // Maps the LLM's mood ("happy", "angry"...) to a SpeakerManager expression name; an exact
        // expression name passes through.
        static std::string expressionFor(const std::string& argMood);
    };
}
