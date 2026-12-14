// ConnectionNotice implementation. See ConnectionNotice.h.

#include "features/connection/ConnectionNotice.h"
#include "skyrim/GameTask.h"

#include "core/LoadEpoch.h"
#include "features/connection/ServerHandshake.h"
#include "net/ServerSocket.h"
#include "ui/ChatView.h"

namespace chim {
    ConnectionNotice& ConnectionNotice::get() {
        // Heap allocated and never deleted, like the network clients that report to it.
        static auto* instance = new ConnectionNotice();
        return *instance;
    }

    void ConnectionNotice::onSocketConnected() {
        // An open socket also means the server process is up again, so a stale API failure is
        // cleared too; the next API request will report again if it still fails. The handshake
        // then asks this connection's server which build it runs, outside stateMutex.
        {
            std::lock_guard lock(stateMutex);
            socketDown = false;
            socketEverOpen = true;
            apiDown = false;
            updateLocked();
        }
        ServerHandshake::get().onSocketConnected();
    }

    void ConnectionNotice::onSocketDisconnected(bool argWasOpen) {
        // Repeated failed retries keep the state unchanged, so they show nothing new. The handshake
        // forgets the build of the connection that ended.
        ServerHandshake::get().onSocketDisconnected();
        std::lock_guard lock(stateMutex);
        socketDown = true;
        socketEverOpen = socketEverOpen || argWasOpen;
        updateLocked();
    }

    void ConnectionNotice::onApiResult(bool argReachable, std::optional<std::uint64_t> argProbeGeneration, bool argReceiptProbe) {
        // Called after every request; only a change of the answer can change what is shown. The
        // handshake hears every result first, outside stateMutex: a failure forgets the server
        // version even while the socket stays open, and the next reached request asks again.
        // A receipt probe from an older generation returns before either side changes. A reachable
        // probe's success does not: the server answered, so the notice can clear.
        if (!ServerHandshake::get().onApiResult(argReachable, argProbeGeneration, argReceiptProbe)) {
            return;
        }
        std::lock_guard lock(stateMutex);
        if (apiDown == !argReachable) {
            return;
        }
        apiDown = !argReachable;
        updateLocked();
    }

    void ConnectionNotice::onSocketDisabled() {
        // Plugin load, before any game runs: the notice itself waits for the first loading screen.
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
        // Marks the reminder for onLoadingFinished(). When the loading screen already closed before
        // this message (it can for a new game), it is shown right away instead.
        auto*      ui = RE::UI::GetSingleton();
        const bool loading = ui && ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
        {
            std::lock_guard lock(stateMutex);
            reminderDue = true;
        }
        if (!loading) {
            onLoadingFinished();
        }
    }

    void ConnectionNotice::onLoadingFinished() {
        // Loading screens also close at every door; only the first one after a game start reminds.
        std::lock_guard lock(stateMutex);
        hudReady = true;
        if (reminderDue && downReported) {
            showLocked(reasonLocked());
        }
        reminderDue = false;
    }

    void ConnectionNotice::checkNow() {
        // The known state answers at once; the socket retry and the health request refresh it. The
        // health answer goes through onApiResult() first (ApiClient's link handler), then here.
        {
            std::lock_guard lock(stateMutex);
            if (downReported) {
                showLocked(reasonLocked());
            }
        }
        spdlog::info("server_link_check");
        ServerSocket::get().retryNow();
        // The same answer refreshes the handshake, but only if no connect, disconnect or API failure
        // came between this request and its answer.
        const auto generation = ServerHandshake::get().connectionGeneration();
        ApiClient::get().get(HEALTH_PATH, [this, generation](const ApiResponse& argResponse) {
            ServerHandshake::get().onHealthAnswer(generation, argResponse);
            onHealthChecked();
        });
    }

    void ConnectionNotice::onHealthChecked() {
        // A server found down by this check was already shown by updateLocked(), or just before by
        // checkNow(); the repeat window keeps it to one notice.
        std::lock_guard lock(stateMutex);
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

    void ConnectionNotice::showLocked(const std::string& argText) {
        // The HUD notification and the chat page are engine and UI work, so they run as a game task.
        // The chat line matters because the HUD is hidden while the chat has focus.
        if (!hudReady) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (argText == lastShownText && now - lastShownAt < REPEAT_WINDOW) {
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::error("server_link_notice_skipped reason=no_task_interface");
            return;
        }
        lastShownText = argText;
        lastShownAt = now;
        spdlog::info("server_link_notice text=\"{}\"", argText);
        // A notice still queued when its game ends is not written into the next game's Recent Context.
        GameTask::add(tasks, [argText, epoch = LoadEpoch::current()]() {
            RE::SendHUDMessage::ShowHUDMessage(argText.c_str(), nullptr, false);
            if (epoch == LoadEpoch::current()) {
                ChatView::addLine({}, argText, "system");
            }
        });
    }
}
