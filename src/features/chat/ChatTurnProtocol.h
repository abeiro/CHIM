// The chat worker side of the chim.dialogue_turn/1 and chim.narrator_turn/1 wire format, without HTTP, the
// clock or the game: the request body and route of one chat submission, strict reading of its acknowledgement,
// polled turn, progressive speeches list and narrator presentation acknowledgement into typed values, the
// settled outcome of a read turn, and the refusal and cancel replies. Every reader keeps the order of the checks
// it replaced and fails closed: a body that does not belong to this exact submission is not read. ChatWorker owns
// the posting, retries, deadlines, cancellation, presentation and receipt order; the presentation report and
// cancel bodies come from DialogueTurnProtocol.

#pragma once

#include "chat.h"
#include "features/chat/NarrationDisplay.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace chim {
    // A turn body that belongs to one chat submission.
    struct ChatTurnView {
        std::uint64_t             revision = 0;
        std::string               status;
        std::chrono::milliseconds expiresIn{ 0 };
        std::string               presentation;  // empty, presented or not_presented
        std::string               presentationReason;
        std::string               errorCode;
        bool                      voiced = false;  // reply.speech is present
        bool                      progressive = false;
        bool                      roleNarration = false;
        bool                      needsFinalDisplay = false;
        std::string               speechStatus;  // empty until speech_delivery, then spoken or not_spoken
        std::string               speechReason;
        std::string               narratorSpeaker;
        std::string               narratorText;
    };

    // The parts of a cancel reply the worker logs. confirmed and previousStatus come from a 200 body. errorCode is
    // parsed from any response body; the caller reads it only for non-200 final statuses.
    struct ChatCancelReply {
        bool        confirmed = false;  // cancelled is true for this exact turn ID
        std::string previousStatus;     // only when confirmed
        std::string errorCode;
    };

    class ChatTurnProtocol {
    public:
        // The server's maximum turn TTL (generation, TTS and playback). A read expires_in_ms is capped at it.
        static constexpr auto TURN_TTL = std::chrono::milliseconds(180000);

        // The creation route: the narrator route for a narrator target, otherwise the dialogue route.
        static const char* requestPath(const ChatSubmission& argSubmission);
        // The creation body, posted and re-sent as the same bytes.
        static std::string requestBody(const ChatSubmission& argSubmission);
        // The turn echoed by a creation or presentation response, read against the submission; nullopt when it is
        // missing or not this turn. argKnownRevision 0 accepts any positive revision.
        static std::optional<ChatTurnView> readEchoedTurn(const std::string& argBody, const ChatSubmission& argSubmission,
            std::uint64_t argKnownRevision);
        // A polled turn body read against the submission and its accepted revision; nullopt when it is not this turn.
        static std::optional<ChatTurnView> readTurn(const std::string& argBody, const ChatSubmission& argSubmission,
            std::uint64_t argKnownRevision);
        // The safe server error code of a refused creation, or empty.
        static std::string refusalCode(const std::string& argBody);
        // Reads a progressive speeches list for a polled turn. False means poll again without settling. True means
        // argView may be settled: it carries the list's turn for role narration and its speech outcome when every
        // receipt is valid and either one line failed or all were spoken. argRoleState keeps the accepted role prefix
        // between polls.
        static bool applySpeeches(const std::string& argBody, const ChatSubmission& argSubmission, std::uint64_t argKnownRevision,
            std::optional<ProgressiveNarrationView>& argRoleState, ChatTurnView& argView);
        // The echoed turn of a presentation acknowledgement that accepted argSentBody for these fences and stored its
        // exact outcome and reason; nullopt otherwise.
        static std::optional<ChatTurnView> readPresentationAck(const std::string& argBody, const TurnFences& argFences,
            const std::string& argSentBody, const ChatSubmission& argSubmission);
        // The settled outcome of a read turn with its detail, or empty while it is still live.
        static std::string terminalOutcome(const ChatTurnView& argView, std::string& argDetail);
        // Reads a cancel reply for argTurnId.
        static ChatCancelReply readCancelReply(const std::string& argBody, const std::string& argTurnId);
    };
}
