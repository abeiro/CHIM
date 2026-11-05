// ConnectionNotice implementation. See ConnectionNotice.h.

#include "features/connection/ConnectionNotice.h"

namespace chim {
    ConnectionNotice& ConnectionNotice::get() {
        // Heap allocated and never deleted, like the network clients that report to it.
        static auto* instance = new ConnectionNotice();
        return *instance;
    }

    void ConnectionNotice::onSocketConnected() {
        // An open socket also means the server process is up again, so a stale API failure is
        // cleared too; the next API request will report again if it still fails.
        std::lock_guard lock(stateMutex);
        socketDown = false;
        socketEverOpen = true;
        apiDown = false;
        updateLocked();
    }

    void ConnectionNotice::onSocketDisconnected(bool argWasOpen) {
        // Repeated failed retries keep the state unchanged, so they show nothing new.
        std::lock_guard lock(stateMutex);
        socketDown = true;
        socketEverOpen = socketEverOpen || argWasOpen;
        updateLocked();
    }

    void ConnectionNotice::onApiResult(bool argReachable) {
        // Called after every request; only a change of the answer can change what is shown.
        std::lock_guard lock(stateMutex);
        if (apiDown == !argReachable) {
            return;
        }
        apiDown = !argReachable;
        updateLocked();
    }

    void ConnectionNotice::onSocketDisabled() {
        // Plugin load, before any game runs: the notice itself waits for onGameStarted().
        std::lock_guard lock(stateMutex);
        socketDisabled = true;
        updateLocked();
    }

    void ConnectionNotice::onApiDisabled() {
        // Same as onSocketDisabled() for the HTTP API.
        std::lock_guard lock(stateMutex);
        apiDisabled = true;
        updateLocked();
    }

    void ConnectionNotice::onGameStarted() {
        // Every new game or loaded save repeats an outage still in progress, once.
        std::lock_guard lock(stateMutex);
        gameRunning = true;
        if (downReported) {
            showLocked(reasonLocked());
        }
    }

    void ConnectionNotice::updateLocked() {
        // downReported changes only here, so each outage gives exactly one "down" and one "restored".
        const bool down = socketDown || apiDown || socketDisabled || apiDisabled;
        if (down && !downReported) {
            downReported = true;
            const auto reason = reasonLocked();
            spdlog::warn("server_link_down reason=\"{}\"", reason);
            showLocked(reason);
        } else if (!down && downReported) {
            downReported = false;
            spdlog::info("server_link_restored");
            showLocked(LINK_RESTORED);
        }
    }

    std::string ConnectionNotice::reasonLocked() const {
        // A configuration problem never fixes itself, so it is named before transient failures.
        if (socketDisabled || apiDisabled) {
            return LINK_DISABLED;
        }
        if (socketDown) {
            return socketEverOpen ? SOCKET_LOST : SOCKET_UNREACHABLE;
        }
        return API_UNREACHABLE;
    }

    void ConnectionNotice::showLocked(const std::string& argText) const {
        // DebugNotification is engine UI, so it runs as a game task. Before a game runs the HUD is not
        // shown; onGameStarted() repeats the notice then.
        if (!gameRunning) {
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::error("server_link_notice_skipped reason=no_task_interface");
            return;
        }
        tasks->AddTask([argText]() { RE::DebugNotification(argText.c_str(), nullptr, false); });
    }
}
