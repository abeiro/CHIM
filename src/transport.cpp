// Implements the diagnostic log, the JSON and log-text helpers shared by the
// transport library, and the WebSocket notification worker.

#include "transport.h"

#include "requests.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <exception>
#include <memory>
#include <string>
#include <system_error>

namespace chim {
    namespace {
        // Bounds for connect (TCP connect and HTTP 101 handshake), idle read
        // polling after the upgrade, reconnect and stop. The close
        // handshake wait is bounded separately by
        // CPPHTTPLIB_WEBSOCKET_CLOSE_TIMEOUT_SECOND (set in CMakeLists.txt).
        constexpr auto        CONNECT_TIMEOUT = std::chrono::seconds(2);
        constexpr auto        WRITE_TIMEOUT = std::chrono::seconds(2);
        constexpr auto        READ_POLL = std::chrono::milliseconds(250);
        constexpr auto        RETRY_INITIAL = std::chrono::milliseconds(1000);
        constexpr auto        RETRY_MAX = std::chrono::milliseconds(10000);
        constexpr int         MAX_MISSED_PONGS = 2;
        constexpr std::size_t MAX_FIELD_VALUE = 128;
        // Deepest object/array nesting accepted from any server JSON.
        constexpr int         MAX_JSON_DEPTH = 16;

        // Current UTC time as "YYYY-MM-DDTHH:MM:SS.mmmZ", written at the start of every log line.
        std::string utcTimestamp() {
            const auto now = std::chrono::system_clock::now();
            const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
            const auto seconds = std::chrono::system_clock::to_time_t(now);

            std::tm utc{};
#ifdef _WIN32
            gmtime_s(&utc, &seconds);
#else
            gmtime_r(&seconds, &utc);
#endif
            char date[32]{};
            std::strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%S", &utc);
            char stamp[40]{};
            std::snprintf(stamp, sizeof(stamp), "%s.%03dZ", date, static_cast<int>(millis));
            return stamp;
        }

        // Short string member of a parsed JSON object, or empty when missing,
        // not a string or longer than MAX_FIELD_VALUE.
        std::string stringField(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return {};
            }
            const auto it = argObject.find(argKey);
            if (it == argObject.end() || !it->is_string() || it->get_ref<const std::string&>().size() > MAX_FIELD_VALUE) {
                return {};
            }
            return it->get<std::string>();
        }

        // A server client ID is exactly 32 lowercase hex characters.
        bool validClientId(const std::string& argId) {
            return argId.size() == 32 && std::all_of(argId.begin(), argId.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            });
        }
    }

    // Copies the text with control bytes written as \xNN, so one record stays on one log line.
    std::string escapeControls(std::string_view argText) {
        static constexpr char HEX[] = "0123456789ABCDEF";
        std::string           out;
        out.reserve(argText.size());
        for (const char ch : argText) {
            const auto byte = static_cast<unsigned char>(ch);
            if (byte < 0x20 || byte == 0x7F) {
                out += "\\x";
                out += HEX[byte >> 4];
                out += HEX[byte & 0x0F];
            } else {
                out += ch;
            }
        }
        return out;
    }

    // Parses server JSON without throwing. Malformed input, or input nested deeper
    // than MAX_JSON_DEPTH, returns a discarded value that callers treat as invalid.
    nlohmann::json parseBoundedJson(const std::string& argText) {
        // nlohmann's parser keeps its nesting state on the heap, not the call
        // stack; the callback marks input deeper than MAX_JSON_DEPTH and stops
        // such values from being stored, and the whole document is then refused.
        bool       tooDeep = false;
        const auto limit = [&tooDeep](int argDepth, nlohmann::json::parse_event_t argEvent, nlohmann::json&) {
            if ((argEvent == nlohmann::json::parse_event_t::object_start || argEvent == nlohmann::json::parse_event_t::array_start) &&
                argDepth >= MAX_JSON_DEPTH) {
                tooDeep = true;
                return false;
            }
            return true;
        };
        auto doc = nlohmann::json::parse(argText, limit, false);
        return tooDeep ? nlohmann::json(nlohmann::json::value_t::discarded) : doc;
    }

    // Creates the log folder if needed and opens a fresh file; a failure leaves isOpen() false.
    Log::Log(const std::filesystem::path& argPath) {
        std::error_code ec;
        std::filesystem::create_directories(argPath.parent_path(), ec);
        memberFile.open(argPath, std::ios::out | std::ios::trunc | std::ios::binary);
    }

    // Builds the line outside the lock, then writes and flushes it under the lock,
    // so lines from different threads never interleave.
    void Log::write(std::string_view argEvent, std::string_view argFields) {
        std::string line = utcTimestamp();
        line += " event=";
        line += argEvent;
        if (!argFields.empty()) {
            line += ' ';
            line += argFields;
        }
        line += '\n';

        std::lock_guard lock(memberMutex);
        if (memberFile.is_open()) {
            memberFile.write(line.data(), static_cast<std::streamsize>(line.size()));
            memberFile.flush();
        }
    }

    // Describes the exception, then writes one line. The log is the only place a worker
    // can record its own failure, so when building or writing this line fails as well
    // (for example, out of memory) the line is dropped on purpose and the worker
    // continues with its cleanup.
    void Log::writeFailure(std::string_view argEvent, std::string_view argPrefix, std::string_view argValue, std::exception_ptr argError) noexcept {
        try {
            std::string fields;
            fields += argPrefix;
            fields += argValue;
            if (!fields.empty()) {
                fields += ' ';
            }
            try {
                if (argError) {
                    std::rethrow_exception(argError);
                }
                fields += "what=unknown";
            } catch (const std::exception& e) {
                fields += "what=" + escapeControls(e.what());
            } catch (...) {
                fields += "what=non_standard_exception";
            }
            write(argEvent, fields);
        } catch (...) {
            // Nothing more can be recorded safely; the caller continues its cleanup.
        }
    }

    // Stores the connection settings; start() validates them.
    NotificationClient::NotificationClient(std::string argUrl, Log& argLog, std::string argReceivedEvent, RequestHandler* argRequests) :
        memberUrl(std::move(argUrl)),
        memberLog(argLog),
        memberReceivedEvent(std::move(argReceivedEvent)),
        memberRequests(argRequests) {}

    // Joins the worker before the members it uses are destroyed.
    NotificationClient::~NotificationClient() {
        stop();
    }

    // Validates the URL, then starts the receive worker. Returns false with a log line
    // when the URL is not a supported ws:// URL or the thread cannot be created; it
    // never waits on the network.
    bool NotificationClient::start() {
        if (memberWorker.joinable()) {
            return true;
        }

        // Constructing the client only parses the URL; it throws for schemes
        // this build does not support (wss:// without a TLS backend).
        bool valid = false;
        try {
            valid = httplib::ws::WebSocketClient(memberUrl).is_valid();
        } catch (const std::exception&) {
            valid = false;
        }
        if (!valid) {
            memberLog.write("ws_config_invalid", "url=" + escapeControls(memberUrl) + " reason=only_plain_ws_urls_are_supported");
            return false;
        }

        memberStopping = false;
        // std::thread throws std::system_error when the OS cannot create a
        // thread. Report it as a disabled transport instead of letting it
        // escape into the plugin entry point.
        try {
            // The thread entry stops any exception, so it cannot end the process.
            memberWorker = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    memberLog.writeFailure("ws_worker_aborted", {}, {}, std::current_exception());
                }
            });
        } catch (const std::system_error& e) {
            memberLog.write("ws_worker_start_failed", "code=" + std::to_string(e.code().value()));
            return false;
        }
        memberLog.write("ws_worker_started", "url=" + escapeControls(memberUrl));
        return true;
    }

    // Sets the stop flag under the wait mutex, so a sleeping retry wakes at once, then joins the worker.
    void NotificationClient::stop() {
        if (!memberWorker.joinable()) {
            return;
        }
        {
            std::lock_guard lock(memberWaitMutex);
            memberStopping = true;
        }
        memberWake.notify_all();
        memberWorker.join();
        memberLog.write("ws_worker_stopped");
    }

    // Worker body: connect, read until failure or stop, then wait with capped
    // exponential backoff and reconnect. The WebSocketClient lives only on
    // this thread, so there is exactly one reader. No game-engine calls.
    void NotificationClient::run() {
        auto     retryDelay = RETRY_INITIAL;
        unsigned attempt = 0;

        while (!memberStopping) {
            // client_id from this connection's welcome frame; a new connection
            // starts without one. Kept outside the try, so an exception still
            // clears the identity the request handler holds.
            std::string connectionClientId;
            try {
                httplib::ws::WebSocketClient ws(memberUrl);
                ws.set_connection_timeout(CONNECT_TIMEOUT);
                ws.set_write_timeout(WRITE_TIMEOUT);
                // cpp-httplib also applies the read timeout to the HTTP 101
                // handshake, so keep it at the connect bound until upgraded and
                // switch to the short idle poll only for the receive loop.
                ws.set_read_timeout(CONNECT_TIMEOUT);
                ws.set_websocket_max_missed_pongs(MAX_MISSED_PONGS);

                ++attempt;
                memberLog.write("ws_connecting", "attempt=" + std::to_string(attempt));
                const auto result = ws.connect();
                if (!result) {
                    memberLog.write("ws_connect_failed", "attempt=" + std::to_string(attempt) +
                                                        " error=" + httplib::to_string(result.error()) +
                                                        " http_status=" + std::to_string(result.status()));
                } else {
                    memberLog.write("ws_connected", "attempt=" + std::to_string(attempt));
                    retryDelay = RETRY_INITIAL;
                    attempt = 0;
                    ws.set_read_timeout(READ_POLL);

                    std::string frame;
                    bool        open = true;
                    while (open && !memberStopping) {
                        switch (ws.read(frame)) {
                        case httplib::ws::Text: {
                            // Frames are at most 64 KiB (transport limit) and JSON
                            // depth is bounded. Parse failures leave a discarded
                            // value and only the raw frame is logged.
                            const auto  doc = parseBoundedJson(frame);
                            const auto  type = stringField(doc, "type");
                            const auto  data = doc.is_object() && type == "notification" ? doc.find("data") : doc.end();
                            const auto  hasData = data != doc.end() && data->is_object();
                            const auto  probeId = hasData ? stringField(*data, "probe_id") : std::string();
                            const auto  clientId = type == "welcome" ? stringField(doc, "client_id") : std::string();
                            std::string fields;
                            if (!probeId.empty()) {
                                fields += "probe_id=" + escapeControls(probeId) + " ";
                            }
                            if (!clientId.empty()) {
                                fields += "client_id=" + escapeControls(clientId) + " ";
                            }
                            fields += "bytes=" + std::to_string(frame.size()) + " frame=" + escapeControls(frame);
                            memberLog.write(memberReceivedEvent, fields);

                            if (type == "welcome" && !connectionClientId.empty()) {
                                // The server sends one welcome per connection. A later
                                // one is a protocol error: keep the established identity
                                // so the cleanup below clears it once, and end this
                                // connection so the retry starts a fresh one.
                                memberLog.write("ws_protocol_error", "reason=repeated_welcome");
                                open = false;
                            } else if (type == "welcome") {
                                connectionClientId = validClientId(clientId) ? clientId : std::string();
                                if (memberRequests && !connectionClientId.empty()) {
                                    memberRequests->onConnection(connectionClientId);
                                }
                            } else if (hasData && memberRequests) {
                                // Only parsing, local fence updates and queueing run
                                // here; HTTP and game-thread waits run on the request
                                // worker, so receipt (including cancellations and
                                // close detection) is never held up by them.
                                try {
                                    memberRequests->onNotification(data->dump(), connectionClientId);
                                } catch (...) {
                                    memberLog.writeFailure("request_handler_error", {}, {}, std::current_exception());
                                }
                            }
                            break;
                        }
                        case httplib::ws::Binary:
                            memberLog.write("ws_binary_ignored", "bytes=" + std::to_string(frame.size()));
                            break;
                        case httplib::ws::Timeout:
                            // Nothing arrived; frame still holds the previous
                            // message and must not be logged again.
                            break;
                        case httplib::ws::Fail:
                        default:
                            open = false;
                            break;
                        }
                    }

                    if (memberRequests && !connectionClientId.empty()) {
                        memberRequests->onConnection(std::string());
                        connectionClientId.clear();
                    }
                    if (memberStopping) {
                        ws.close(httplib::ws::CloseStatus::GoingAway, "client stopping");
                        memberLog.write("ws_closed", "reason=stop");
                        break;
                    }
                    memberLog.write("ws_disconnected");
                }
            } catch (...) {
                memberLog.writeFailure("ws_worker_error", {}, {}, std::current_exception());
            }
            if (memberRequests && !connectionClientId.empty()) {
                // The connection ended with an exception after a welcome, so the
                // identity was not cleared above.
                try {
                    memberRequests->onConnection(std::string());
                } catch (...) {
                    memberLog.writeFailure("ws_worker_error", {}, {}, std::current_exception());
                }
            }

            if (memberStopping) {
                break;
            }
            memberLog.write("ws_retry_wait", "delay_ms=" + std::to_string(retryDelay.count()));
            {
                std::unique_lock lock(memberWaitMutex);
                memberWake.wait_for(lock, retryDelay, [this]() { return memberStopping.load(); });
            }
            retryDelay = (std::min)(retryDelay * 2, RETRY_MAX);
        }
    }
}
