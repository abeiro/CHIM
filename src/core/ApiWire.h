// Shared API wire helpers for chim_transport sources only: the bounded retry POST of one serialized
// result body and the strict JSON member readers its callers share. The HTTP primitives
// themselves are declared in json_http.h and defined in ApiWire.cpp. The plugin and CLI targets do not
// include this header (they do not link httplib or JSON). Nothing here touches the game.

#pragma once

#include "json_http.h"
#include "transport.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>

namespace chim {
    namespace api {
        // The longest one bounded API exchange may take, connect and body included.
        constexpr auto HTTP_MAX_TIMEOUT = std::chrono::milliseconds(3000);
        // Wait between two posts of the same bytes, and the shortest attempt still worth starting.
        constexpr auto RESULT_POST_BACKOFF = std::chrono::milliseconds(250);
        constexpr auto MIN_POST_ATTEMPT = std::chrono::milliseconds(200);

        // Whether one bounded post was acknowledged, and the last HTTP status seen (0 for none).
        struct PostOutcome {
            bool acknowledged = false;
            int  httpStatus = 0;
        };

        // Posts the same serialized body at most 3 times (transport error or 502/503/504) within argDeadline,
        // never starting an attempt once argStopping is set. Logs <argEvent>_posted, _ack_mismatch, _refused,
        // _post_failed and _unacknowledged with argSummary. argAcknowledges receives the body of a 200 response.
        // argEchoesTurn reads an acknowledgement that echoes the whole turn up to MAX_TURN_RESPONSE_BYTES; a larger
        // one logs _response_too_large and is never retried.
        PostOutcome postWithRetry(const std::string& argApiBase, Log& argLog, const std::atomic<bool>& argStopping, const std::string& argPath,
            const std::string& argSerialized, std::chrono::steady_clock::time_point argDeadline, const std::string& argEvent,
            const std::string& argSummary, const std::function<bool(const std::string&)>& argAcknowledges, bool argEchoesTurn = false);

        // Statuses after which the same body may be posted again: the app or its proxy was unavailable.
        bool transientStatus(int argStatus);

        // Returns a string member, or nullptr when it is missing or not a string.
        const std::string* stringMember(const nlohmann::json& argObject, const char* argKey);

        // Unsigned integer member in [1, 2^53 - 1], or 0.
        std::uint64_t revisionMember(const nlohmann::json& argObject, const char* argKey);

        // An integer member in [0, UINT32_MAX] (load generations start at 0).
        bool uint32Member(const nlohmann::json& argObject, const char* argKey, std::uint32_t& argOut);

        // expires_in_ms in [0, 300000] (the server's TTL limit), or -1.
        long long expiryMember(const nlohmann::json& argDoc);
    }
}
