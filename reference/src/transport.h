// Shared transport layer: the thread-safe diagnostic log and the WebSocket client
// that receives server notifications and passes them to the request handler.

#pragma once

#include <atomic>
#include <condition_variable>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace chim {
    // Line-oriented diagnostic log. Every line starts with a UTC ISO 8601
    // timestamp with milliseconds and an event name, and is flushed
    // immediately. Safe to call from any thread.
    class Log {
    public:
        // Opens a fresh log file at argPath, creating its folder; a failure leaves the log closed.
        explicit Log(const std::filesystem::path& argPath);

        // True when the log file could be opened.
        [[nodiscard]] bool isOpen() const { return memberFile.is_open(); }

        // Writes "<timestamp> event=<argEvent> <argFields>". argFields is copied
        // as data; it is never interpreted as a format string.
        void write(std::string_view argEvent, std::string_view argFields = {});

        // Writes "<timestamp> event=<argEvent> <argPrefix><argValue> what=<message>" for
        // a caught exception; a non-standard exception is written as
        // what=non_standard_exception. Worker error paths call it from their catch-all
        // handlers, so it never throws: if the line cannot be built or written, it is dropped.
        void writeFailure(std::string_view argEvent, std::string_view argPrefix, std::string_view argValue, std::exception_ptr argError) noexcept;

    private:
        std::mutex    memberMutex;
        std::ofstream memberFile;
    };

    // Keeps one log line per record: control bytes become \xNN, all other
    // bytes (including UTF-8 sequences) are copied unchanged.
    std::string escapeControls(std::string_view argText);

    class RequestHandler;

    // Receives server notifications over a plain ws:// WebSocket on one
    // background worker that owns the connection exclusively (single reader).
    // Every text frame is logged verbatim, then parsed with a real JSON parser:
    // the welcome client_id is kept for the current connection only and passed
    // to argRequests (if any) with every notification's data object. argRequests
    // only parses and queues on this thread; it never performs HTTP here.
    class NotificationClient {
    public:
        // Stores the connection settings only; nothing connects until start().
        NotificationClient(std::string argUrl, Log& argLog, std::string argReceivedEvent, RequestHandler* argRequests = nullptr);
        // Stops and joins the worker.
        ~NotificationClient();

        NotificationClient(const NotificationClient&) = delete;
        NotificationClient& operator=(const NotificationClient&) = delete;

        // Validates the URL and starts the worker. Never waits on the network.
        bool start();

        // Signals the worker and joins it. Bounded by the connect, read-poll and
        // close timeouts in transport.cpp. Must not be called under the Windows
        // loader lock (DllMain or static destructors of a DLL).
        void stop();

    private:
        // Worker loop: connect, receive, back off and reconnect until stopped.
        void run();

        std::string             memberUrl;
        Log&                    memberLog;
        std::string             memberReceivedEvent;
        RequestHandler*         memberRequests;
        std::atomic<bool>       memberStopping{ false };
        std::mutex              memberWaitMutex;
        std::condition_variable memberWake;
        std::thread             memberWorker;
    };
}
