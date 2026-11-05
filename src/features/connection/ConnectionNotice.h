// Tells the player on screen (RE::DebugNotification) when the plugin cannot reach the CHIM server:
// the WebSocket fails to connect or drops, or HTTP API requests get no answer. Only changes are
// shown: one notice when the link goes down, one when it is back, and a reminder when a game starts
// while it is still down, so a server that stays offline never floods the screen.

#pragma once

#include <mutex>
#include <string>

namespace chim {
    // Shared link state for the socket and the API. The on* methods may be called from any thread;
    // notices are always shown from the game thread through the SKSE task interface.
    class ConnectionNotice {
    public:
        static constexpr auto SOCKET_UNREACHABLE = "CHIM: cannot connect to the server.";
        static constexpr auto SOCKET_LOST = "CHIM: lost connection to the server.";
        static constexpr auto API_UNREACHABLE = "CHIM: the server is not answering.";
        static constexpr auto LINK_DISABLED = "CHIM: server connection disabled, check chim.ini.";
        static constexpr auto LINK_RESTORED = "CHIM: connected to the server again.";

        // Returns the shared instance. It lives for the whole process.
        static ConnectionNotice& get();

        // Socket thread: a connection to the server opened.
        void onSocketConnected();

        // Socket thread: a connection attempt failed (argWasOpen false) or an open link dropped.
        void onSocketDisconnected(bool argWasOpen);

        // API worker: a queued request got an HTTP answer (true) or none at all (false).
        void onApiResult(bool argReachable);

        // Plugin load: the socket or the API client refused to start (bad URL in chim.ini), so that
        // link stays down for the whole session.
        void onSocketDisabled();

        // Plugin load: the API client refused to start; same handling as onSocketDisabled().
        void onApiDisabled();

        // Game thread: a new game or a loaded save is now running. From here on changes are shown,
        // and a link that is already down is reported again, because a notice sent at the main
        // menu is not visible to the player.
        void onGameStarted();

    private:
        ConnectionNotice() = default;

        // Applies a changed state under the lock: shows the reason when the link just went down and
        // the restored notice when every part is back. Called with stateMutex held.
        void updateLocked();

        // Text that explains the current outage, the most specific reason first. stateMutex held.
        std::string reasonLocked() const;

        // Queues argText as an on-screen notice on the game thread; does nothing before a game runs.
        void showLocked(const std::string& argText) const;

        mutable std::mutex stateMutex;
        bool               socketDown = false;
        // True once any socket connection opened, so a later failure reads as "lost".
        bool               socketEverOpen = false;
        bool               socketDisabled = false;
        bool               apiDown = false;
        bool               apiDisabled = false;
        // True while a "down" notice is outstanding and no "restored" notice followed it yet.
        bool               downReported = false;
        bool               gameRunning = false;
    };
}
