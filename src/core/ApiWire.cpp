// Implements the bounded HTTP exchanges with the configured API (json_http.h) and the shared API wire
// helpers (ApiWire.h): one bounded client per exchange, size-counted turn reads and posts, the bounded
// retry POST of one serialized body and the strict JSON member readers. Every wait here happens on the
// calling worker thread; nothing touches the game or decides what a response means for a turn.

#include "core/ApiWire.h"

#include "core/ServerUrl.h"

#include <algorithm>
#include <thread>

namespace chim {
    namespace {
        using json = nlohmann::json;

        // Every HTTP exchange is bounded: TCP connect, each read/write, the
        // whole request (max timeout) and the response body size. These waits
        // happen on the calling worker, never on the receive thread.
        constexpr auto        HTTP_CONNECT_TIMEOUT = std::chrono::seconds(2);
        constexpr auto        HTTP_IO_TIMEOUT = std::chrono::seconds(2);
        constexpr std::size_t MAX_RESPONSE_BYTES = 16384;
        // The one serialized result body may be posted at most this many times, all
        // within the local deadline, when no valid acknowledgement arrives.
        constexpr int           MAX_RESULT_POSTS = 3;
        // The server's TTL limit (300 s); a larger expires_in_ms is refused as malformed.
        constexpr long long     MAX_QUERY_BUDGET_MS = 300000;
        constexpr std::uint64_t MAX_REVISION = 9007199254740991ULL;

        // Appends a turn body up to MAX_TURN_RESPONSE_BYTES and flags anything larger. The library reports its own
        // size refusal as the same read error as a dropped connection, so the size is counted here instead.
        httplib::ContentReceiver boundedBody(std::string& argBody, bool& argOverflow) {
            return [&argBody, &argOverflow](const char* argData, std::size_t argLength) {
                if (argLength > MAX_TURN_RESPONSE_BYTES - argBody.size()) {
                    argOverflow = true;
                    return false;
                }
                argBody.append(argData, argLength);
                return true;
            };
        }
    }

    // Applies the bounded waits once to every API client; the prefix is joined in front of each route.
    ApiClient::ApiClient(const std::string& argOrigin, std::string argPrefix, std::chrono::milliseconds argMaxTimeout) :
        memberPrefix(std::move(argPrefix)) {
        if (argOrigin.empty()) {
            return;
        }
        memberClient = std::make_unique<httplib::Client>(argOrigin);
        memberClient->set_connection_timeout(HTTP_CONNECT_TIMEOUT);
        memberClient->set_read_timeout(HTTP_IO_TIMEOUT);
        memberClient->set_write_timeout(HTTP_IO_TIMEOUT);
        memberClient->set_max_timeout(argMaxTimeout);
        memberClient->set_payload_max_length(MAX_RESPONSE_BYTES);
        memberClient->set_keep_alive(false);
        memberClient->set_follow_location(false);
    }

    // Builds an HTTP client for the configured API base with every wait bounded (see json_http.h). The base was
    // validated at startup; anything other than a plain http:// base gets a client that never connects, so the
    // text is never handed to the library and no request can reach another address or drop to plain text.
    ApiClient makeApiClient(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout) {
        const auto url = ServerUrl::parse(argApiBase);
        if (!url || url->scheme() != ServerUrl::Scheme::HTTP) {
            return ApiClient(std::string(), std::string(), argMaxTimeout);
        }
        return ApiClient(url->httpOrigin(), url->path(), argMaxTimeout);
    }

    // This GET checks Content-Length and counts the received bytes itself (plain, chunked or unframed bodies
    // alike). The library limit stays one receive buffer above the route limit, so it never refuses a body first.
    TurnResponse getTurnResource(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout, const std::string& argPath) {
        auto client = makeApiClient(argApiBase, argMaxTimeout);
        client.set_payload_max_length(MAX_TURN_RESPONSE_BYTES + CPPHTTPLIB_RECV_BUFSIZ);
        TurnResponse result;
        int  status = 0;
        bool overflow = false;
        const auto response = client.Get(argPath,
            [&](const httplib::Response& argResponse) {
                status = argResponse.status;
                if (argResponse.has_header("Content-Length") && argResponse.get_header_value_u64("Content-Length") > MAX_TURN_RESPONSE_BYTES) {
                    overflow = true;
                    return false;
                }
                return true;
            },
            boundedBody(result.body, overflow));
        if (overflow && status == 200) {
            // Only a successful status makes the size a definite refusal; any other oversized reply stays a retryable failure.
            result.body.clear();
            result.tooLarge = true;
            return result;
        }
        if (!response) {
            result.body.clear();
            result.error = response.error();
            return result;
        }
        result.status = response->status;
        return result;
    }

    // The library's Post has no response handler, so an aborted body carries no status and any over-limit body
    // is refused. The server's error bodies are a few hundred bytes, so a real 502/503/504 stays retryable.
    TurnResponse postTurnRequest(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout, const std::string& argPath,
        const std::string& argBody) {
        auto client = makeApiClient(argApiBase, argMaxTimeout);
        client.set_payload_max_length(MAX_TURN_RESPONSE_BYTES + CPPHTTPLIB_RECV_BUFSIZ);
        TurnResponse result;
        bool overflow = false;
        const auto response = client.Post(argPath, httplib::Headers(), argBody, "application/json", boundedBody(result.body, overflow));
        if (overflow) {
            result.body.clear();
            result.tooLarge = true;
            return result;
        }
        if (!response) {
            result.body.clear();
            result.error = response.error();
            return result;
        }
        result.status = response->status;
        return result;
    }

    // Serializes JSON, replacing invalid UTF-8 from game strings instead of throwing.
    std::string dumpJson(const json& argValue) {
        return argValue.dump(-1, ' ', false, json::error_handler_t::replace);
    }

    namespace api {
        // Posts one serialized body until it is acknowledged, refused or out of attempts.
        // Retries only after a transport error or a gateway status, waits RESULT_POST_BACKOFF
        // between attempts and never starts an attempt that cannot finish before argDeadline.
        PostOutcome postWithRetry(const std::string& argApiBase, Log& argLog, const std::atomic<bool>& argStopping, const std::string& argPath,
            const std::string& argSerialized, std::chrono::steady_clock::time_point argDeadline, const std::string& argEvent,
            const std::string& argSummary, const std::function<bool(const std::string&)>& argAcknowledges, bool argEchoesTurn) {
            // Serialized once by the caller. A retry re-sends these exact bytes and
            // never captures or presents again; the server stores the first and
            // answers an identical repeat as a duplicate.
            for (int attempt = 1;; ++attempt) {
                if (argStopping || std::chrono::steady_clock::now() >= argDeadline) {
                    return { false, 0 };
                }
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(argDeadline - std::chrono::steady_clock::now());
                // A zero max timeout would mean unbounded in cpp-httplib, so at least 1 ms.
                const auto timeout = (std::max)(std::chrono::milliseconds(1), (std::min)(std::chrono::milliseconds(HTTP_MAX_TIMEOUT), left));
                // An acknowledgement that echoes the whole turn is read with the turn limit; every other route keeps the general one.
                TurnResponse response;
                if (argEchoesTurn) {
                    response = postTurnRequest(argApiBase, timeout, argPath, argSerialized);
                } else {
                    auto       client = makeApiClient(argApiBase, timeout);
                    const auto result = client.Post(argPath, argSerialized, "application/json");
                    if (result) {
                        response.status = result->status;
                        response.body = result->body;
                    } else {
                        response.error = result.error();
                    }
                }
                const auto attemptField = " attempt=" + std::to_string(attempt);
                bool       retry = false;
                if (response.tooLarge) {
                    // A definite refusal: the same bytes would only bring back the same oversized answer.
                    argLog.write(argEvent + "_response_too_large", argSummary + attemptField + " limit_bytes=" + std::to_string(MAX_TURN_RESPONSE_BYTES));
                    return { false, 0 };
                } else if (response.status == 0) {
                    // Includes a lost acknowledgement: the server may already have stored it.
                    argLog.write(argEvent + "_post_failed", argSummary + attemptField + " error=" + httplib::to_string(response.error));
                    retry = true;
                } else if (response.status == 200) {
                    const bool matched = argAcknowledges(response.body);
                    argLog.write(argEvent + (matched ? "_posted" : "_ack_mismatch"), argSummary + attemptField + " http_status=200");
                    return { matched, 200 };
                } else {
                    argLog.write(argEvent + "_refused", argSummary + attemptField + " http_status=" + std::to_string(response.status));
                    retry = transientStatus(response.status);
                    if (!retry) {
                        return { false, response.status };
                    }
                }
                if (attempt >= MAX_RESULT_POSTS || argDeadline - std::chrono::steady_clock::now() < RESULT_POST_BACKOFF + MIN_POST_ATTEMPT) {
                    argLog.write(argEvent + "_unacknowledged", argSummary + attemptField);
                    return { false, 0 };
                }
                std::this_thread::sleep_for(RESULT_POST_BACKOFF);
            }
        }

        // 502, 503 and 504 mean the app or its proxy was unavailable, so the same body may be sent again.
        bool transientStatus(int argStatus) {
            return argStatus == 502 || argStatus == 503 || argStatus == 504;
        }

        // Returns a string member, or nullptr when it is missing or not a string.
        const std::string* stringMember(const json& argObject, const char* argKey) {
            const auto it = argObject.find(argKey);
            return it != argObject.end() && it->is_string() ? &it->get_ref<const std::string&>() : nullptr;
        }

        // Unsigned integer member in [1, MAX_REVISION], or 0.
        std::uint64_t revisionMember(const json& argObject, const char* argKey) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end() || !it->is_number_integer()) {
                return 0;
            }
            if (it->is_number_unsigned()) {
                const auto value = it->get<std::uint64_t>();
                return value <= MAX_REVISION ? value : 0;
            }
            const auto value = it->get<std::int64_t>();
            return value >= 1 && static_cast<std::uint64_t>(value) <= MAX_REVISION ? static_cast<std::uint64_t>(value) : 0;
        }

        // An integer member in [0, UINT32_MAX] (load generations start at 0).
        bool uint32Member(const json& argObject, const char* argKey, std::uint32_t& argOut) {
            const auto it = argObject.find(argKey);
            if (it == argObject.end() || !it->is_number_integer()) {
                return false;
            }
            if (it->is_number_unsigned()) {
                const auto value = it->get<std::uint64_t>();
                if (value > 0xFFFFFFFFULL) {
                    return false;
                }
                argOut = static_cast<std::uint32_t>(value);
                return true;
            }
            const auto value = it->get<std::int64_t>();
            if (value < 0 || value > 0xFFFFFFFFLL) {
                return false;
            }
            argOut = static_cast<std::uint32_t>(value);
            return true;
        }

        // expires_in_ms in [0, MAX_QUERY_BUDGET_MS], or -1. Range-checked in the
        // JSON value's native signedness before any signed conversion.
        long long expiryMember(const json& argDoc) {
            const auto expires = argDoc.find("expires_in_ms");
            if (expires == argDoc.end()) {
                return -1;
            }
            if (expires->is_number_unsigned()) {
                const auto value = expires->get<std::uint64_t>();
                return value <= static_cast<std::uint64_t>(MAX_QUERY_BUDGET_MS) ? static_cast<long long>(value) : -1;
            }
            if (expires->is_number_integer()) {
                const auto value = expires->get<std::int64_t>();
                return value >= 0 && value <= MAX_QUERY_BUDGET_MS ? value : -1;
            }
            return -1;
        }
    }
}
