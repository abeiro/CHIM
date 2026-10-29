// The game side of the chim.request/1 stored-request wire format, without HTTP or the game: strict reading
// of a fetched request (an inert diagnostic result or a game.player_location query) and the location result
// body with the check that its acknowledgement echoes exactly what was sent. Every reader reports the first
// failing check in the established order, so callers log the same reason as before. RequestHandler keeps the
// fetch, the recent-ID cache, the local deadline, the capture and the post.

#pragma once

#include "json_http.h"
#include "requests.h"

#include <string>

namespace chim {
    // The kind of a fetched stored request, set only when the caller must retain its ID.
    enum class StoredRequestKind {
        UNRECOGNIZED,    // rejected before its kind was accepted; a later notification may retry it
        DIAGNOSTIC,      // an accepted diagnostic result
        PLAYER_LOCATION  // a player-location query, retained even when a later check rejects it
    };

    // One fetched stored request. rejection is the first failing check as a log reason, empty when accepted.
    struct StoredRequest {
        StoredRequestKind kind = StoredRequestKind::UNRECOGNIZED;
        std::string       rejection;
        std::string       diagnosticPayload;  // DIAGNOSTIC only: the result object as JSON text
        long long         expiresMs = -1;     // an accepted PLAYER_LOCATION only
    };

    // One location result as it is posted, and re-sent unchanged on a retry.
    struct LocationResult {
        std::string body;
        std::string status;     // "completed" or "failed"
        std::string errorCode;  // empty when completed
    };

    // Reads stored requests and builds the location result. Holds no state; every method is pure.
    class LocationQueryProtocol {
    public:
        // The kind name of an inert diagnostic result, as it appears in the request and the log.
        static constexpr const char* KIND_DIAGNOSTIC = "diagnostic.result";

        // The stored request route for a request ID.
        static std::string requestPath(const std::string& argRequestId);
        // The result route for a request ID.
        static std::string resultPath(const std::string& argRequestId);

        // Reads a fetched stored request for argRequestId and the connection argClientId (empty when closed).
        static StoredRequest readRequest(const std::string& argBody, const std::string& argRequestId, const std::string& argClientId);
        // The captured location, or the capture error, as the result body for argClientId. A non-finite position
        // is sent as GAME_NOT_READY.
        static LocationResult resultBody(const std::string& argClientId, const CaptureOutcome& argOutcome);
        // A result acknowledgement must accept this request for the sent client and exact terminal outcome.
        static bool acknowledgesResult(const std::string& argAck, const std::string& argRequestId, const std::string& argSent);
    };
}
