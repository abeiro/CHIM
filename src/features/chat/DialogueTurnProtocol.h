// The game side of the chim.dialogue_turn/1 wire format, without HTTP or the game: strict reading of the
// dialogue notifications, of the fetched turn in its capture, reply and progressive phases and of the
// progressive speeches list into typed values, and the snapshot, presentation and cancel bodies with the
// checks that their acknowledgements echo exactly what was sent. Every reader reports the first failing
// check in the established order, so callers log the same reason as before. Nothing here changes local
// fence state, measures deadlines, presents, plays or reports: RequestHandler owns that coordination and its
// order. The form and optional-text writers here are shared with RequestHandler's location result.

#pragma once

#include "features/chat/NarrationDisplay.h"
#include "json_http.h"
#include "requests.h"
#include "voice.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // A dialogue.turn or dialogue.cancel notification whose fences are well formed.
    struct TurnNotice {
        TurnFences                 fences;
        bool                       cancel = false;  // dialogue.cancel
        std::optional<std::string> phase;           // dialogue.turn only; absent when missing or not a string
    };

    // A capture-phase turn accepted for this client.
    struct CaptureTurn {
        std::uint32_t rid = 0;
        long long     expiresMs = 0;
        bool          segmented = false;  // speech_mode segments_v1: playback follows once the snapshot is posted
    };

    // A reply-phase turn, read in two steps so the caller's expiry check keeps its place between them.
    // readReplyTurn reports a segmented turn before any other check, because the progressive owner handles it.
    // Otherwise rejection names the first failing reply check and, for a reply that is not ready,
    // notPresentedReason is the outcome still owed for it. Only after the caller has accepted the remaining
    // time does readReplySpeech fill the reply, its provenance and any speech job from the same parsed turn.
    struct ReplyTurn {
        nlohmann::json              doc;  // the parsed turn, kept for readReplySpeech
        bool                        segmented = false;
        std::string                 rejection;
        std::string                 notPresentedReason;
        std::uint32_t               rid = 0;
        bool                        narration = false;
        bool                        voicedNarration = false;
        std::vector<DisplaySegment> segments;
        long long                   expiresMs = 0;
        // Filled by readReplySpeech.
        std::string                 speaker;
        std::string                 text;
        ReferenceProvenance         expected;
        std::string                 speechRejection;
        // A spoken reply's job with the turn's original fences, owner and load; the caller sets the deadline.
        std::optional<VoiceJob>     voice;
        bool                        spokenTextFits = true;  // false when the spoken text was refused as unbounded
    };

    // What every progressive turn read must echo: the fences, the client and the load generation the sequence
    // started in, which must also still be the current one.
    struct SegmentIdentity {
        TurnFences    fences;
        std::string   clientId;
        std::uint32_t sequenceLoadGeneration = 0;
        std::uint32_t currentLoadGeneration = 0;
    };

    // The state of a polled progressive turn.
    enum class SegmentTurnState {
        MISMATCH,  // not this exact turn, client or load
        WAITING,   // queued or still capturing
        ENDED,     // neither generating nor ready
        ACTIVE
    };

    // One validated progressive speech line.
    struct SegmentLine {
        SpeechMeta                 meta;
        std::string                text;
        std::string                delivery;        // empty, "spoken" or "not_spoken"
        std::optional<std::string> deliveryReason;  // the receipt's reason, when one is recorded
        std::size_t                displayStart = 0;  // role lists only
        std::size_t                segmentCount = 0;  // role lists only
    };

    // One validated speeches list that extends the accepted prefix. endReason is the delivery reason that ends
    // the sequence at the first failing check; it is empty when the list is accepted.
    struct SegmentList {
        std::string                             endReason;
        std::string                             format;
        std::optional<ProgressiveNarrationView> roles;
        bool                                    complete = false;
        std::vector<SegmentLine>                lines;
        std::vector<std::string>                descriptions;
        std::string                             target;  // frozen target identity
        std::uint32_t                           rid = 0;
        ReferenceProvenance                     provenance;
        std::string                             speaker;
        long long                               expiresMs = -1;
    };

    // One serialized report: the route, the exact bytes posted (and re-sent on a retry) and its log summary.
    struct TurnReport {
        std::string path;
        std::string body;
        std::string summary;
    };

    class DialogueTurnProtocol {
    public:
        // The fetched turn route for a turn ID; the speeches list is this path plus "/speeches".
        static std::string turnPath(const std::string& argTurnId);
        // The progressive cancel route.
        static constexpr const char* CANCEL_PATH = "/api/v1/dialogue/cancel";

        // Reads the fences and phase of an already parsed dialogue.turn or dialogue.cancel notification; false when malformed.
        static bool readNotice(const nlohmann::json& argData, TurnNotice& argOut);

        // Reads a capture-phase turn for argClientId; returns the first rejection reason, empty when accepted.
        static std::string readCaptureTurn(const std::string& argBody, const TurnFences& argFences, const std::string& argClientId,
            CaptureTurn& argOut);
        // The one-actor activation list for a captured target.
        static std::string activationActors(const DialogueSnapshot& argSnapshot);
        // The captured snapshot or the capture error as the snapshot result body.
        static TurnReport snapshotReport(const std::string& argClientId, const TurnFences& argFences, const SnapshotOutcome& argOutcome);
        // A snapshot acknowledgement must accept these fences and echo the client and the stored snapshot or error.
        static bool acknowledgesSnapshot(const std::string& argAck, const TurnFences& argFences, const std::string& argSent);

        // Reads a reply-phase turn up to and including its expiry; no speech is read yet.
        static ReplyTurn readReplyTurn(const std::string& argBody, const TurnFences& argFences);
        // Reads the accepted reply, its provenance and any speech for argClientId from argTurn's parsed turn. Call
        // only for a turn readReplyTurn accepted and whose expiry the caller has checked; the first failing speech
        // check is left in speechRejection.
        static void readReplySpeech(ReplyTurn& argTurn, const TurnFences& argFences, const std::string& argClientId);
        // A presented or not_presented observation as the presentation report body.
        static TurnReport presentationReport(const TurnFences& argFences, bool argPresented, const std::string& argReason);
        // A presentation acknowledgement must accept these fences and echo the outcome and reason (null when presented).
        static bool acknowledgesPresentation(const std::string& argAck, const TurnFences& argFences, const std::string& argSent);

        // Reads a polled progressive turn. The body of a non-200 response is never read.
        static SegmentTurnState readSegmentTurn(const std::string& argBody, const SegmentIdentity& argIdentity);
        // Reads a speeches list against the accepted format, roles, line descriptions and target of this sequence.
        static SegmentList readSegmentList(const std::string& argBody, const SegmentIdentity& argIdentity, const std::string& argFormat,
            const ProgressiveNarrationView* argRoles, const std::vector<std::string>& argLines, const std::string& argTarget);
        // After a lost final presentation acknowledgement: true only when the stored turn shows this exact final display presented.
        static bool confirmsFinalDisplay(const std::string& argStoredBody, const SegmentIdentity& argIdentity, const std::string& argListBody,
            const ProgressiveNarrationView& argRoles);
        // The best-effort progressive cancel body with the sequence's original fences.
        static std::string cancelBody(const TurnFences& argFences, const std::string& argClientId, std::uint32_t argLoadGeneration);

        // The dialogue roles joined with single spaces, never an aside.
        static std::string dialogueProjection(const std::vector<DisplaySegment>& argSegments);
        // True when every role in [argBegin, argEnd) is dialogue.
        static bool allDialogue(const std::vector<DisplaySegment>& argSegments, std::size_t argBegin, std::size_t argEnd);
    };

    // The turn's fences as log fields.
    std::string fenceFields(const TurnFences& argFences);

    // A runtime form ID as 8 uppercase hex digits, as the server expects.
    std::string formIdHex(std::uint32_t argId);

    // A form as an object with "id" and "name"; a missing name is sent as null.
    nlohmann::json formJson(const FormRef& argForm);

    // An optional game string as JSON text, or null when absent.
    nlohmann::json optionalText(const std::optional<std::string>& argText);
}
