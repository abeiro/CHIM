// WebSocket connection the CHIM server pushes messages through. One worker thread owns the
// connection: it connects, reads messages, and reconnects with a growing delay when the link drops.

#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace chim {
    // Single shared WebSocket client. Received text frames are parsed as JSON and passed to the
    // message handler; everything runs on the socket thread, never on the game thread.
    class ServerSocket {
    public:
        static constexpr auto CONNECT_TIMEOUT = std::chrono::seconds(3);
        static constexpr auto WRITE_TIMEOUT = std::chrono::seconds(3);
        // How long one read waits before checking the connection again.
        static constexpr auto READ_POLL = std::chrono::seconds(1);
        static constexpr auto RETRY_INITIAL = std::chrono::seconds(1);
        static constexpr auto RETRY_MAX = std::chrono::seconds(30);
        static constexpr int MAX_MISSED_PONGS = 2;
        // Longest frame text copied into the log; the rest is cut.
        static constexpr std::size_t MAX_LOGGED_FRAME = 1024;

        // Called on the socket thread for each JSON message. Must return quickly and must not touch
        // game objects; use the SKSE task interface to reach the game thread.
        using MessageHandler = std::function<void(const nlohmann::json&)>;
        // Called on the socket thread each time a connection is established.
        using ConnectedHandler = std::function<void()>;

        // Returns the shared client. It lives for the whole process and is never destroyed:
        // SKSE never unloads plugins, and joining a thread during DLL unload is unsafe.
        static ServerSocket& get();

        // Accepts ws://host[:port]/path or http://host[:port]/path (read as ws://, as when Apache
        // proxies the socket under a path) and starts the worker. Returns false, and logs why, when
        // the URL is invalid or the client already runs. Never waits on the network.
        bool start(const std::string& argUrl, MessageHandler argOnMessage, ConnectedHandler argOnConnected);

        // client_id from the server's welcome message on the current connection; empty while
        // disconnected or before the welcome arrives. Safe from any thread.
        std::string clientId() const;

    private:
        ServerSocket() = default;

        // Worker loop: connect, read until the link fails, wait, and try again, for the whole process.
        void run();

        // Handles one text frame: logs it, keeps the welcome client_id and passes the JSON on.
        void onFrame(const std::string& argFrame);

        // Sets or clears the current client_id under the lock.
        void setClientId(const std::string& argClientId);

        mutable std::mutex mutex;
        std::string        currentClientId;
        std::thread        worker;
        bool               running = false;
        // Written by start() before the worker exists, then only read by the worker.
        std::string        url;
        MessageHandler     onMessage;
        ConnectedHandler   onConnected;
    };
}
