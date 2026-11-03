// Checks the configured editor destination with the shared address parser and gates the injected native browser opener.
#include "features/menu/BrowserShortcut.h"

#include "core/ServerUrl.h"

#include <algorithm>
#include <utility>

namespace chim {
    // Re-checks the address PluginConfig resolved, so the opener only ever receives a canonical http:// URL; https://
    // is refused like the other endpoints in this build. The parser accepts printable ASCII only, so conversion to the
    // Windows wide API is lossless.
    std::string BrowserShortcut::editorDestination(std::string_view argDestination) {
        const auto url = ServerUrl::parse(argDestination);
        if (!url || url->scheme() != ServerUrl::Scheme::HTTP) {
            return {};
        }
        return url->text();
    }

    // Keep raw configuration out of state/logs, including malformed credentials and controls.
    BrowserShortcut::BrowserShortcut(std::string_view argDestination, bool argConfigured, Opener argOpener, std::function<void()> argNotify)
        : memberDestination(editorDestination(argDestination)), memberOpener(std::move(argOpener)), memberNotify(std::move(argNotify)) {
        memberConfiguration = !argConfigured ? "not_configured" : (memberDestination.empty() ? "invalid_url" : "ready");
    }

    // Standalone owners must release an injected blocking opener before destruction; plugin ownership is process lifetime.
    BrowserShortcut::~BrowserShortcut() {
        stop();
    }

    // A failed thread start leaves the feature unavailable, without an OS invocation or automatic retry.
    bool BrowserShortcut::start() {
        std::lock_guard lock(memberMutex);
        if (memberDestination.empty() || !memberOpener || memberThread.joinable() || memberStopping) {
            return false;
        }
        memberRunning = true;
        try {
            memberThread = std::thread([this]() {
                try {
                    run();
                } catch (...) {
                    {
                        std::lock_guard failedLock(memberMutex);
                        memberRunning = false;
                        memberActive = false;
                        memberWaiting.reset();
                        memberResult.reset();
                    }
                    try {
                        if (memberNotify) {
                            memberNotify();
                        }
                    } catch (...) {
                    }
                }
            });
        } catch (...) {
            memberRunning = false;
            return false;
        }
        return true;
    }

    // The global active slot refuses other sessions instead of accumulating attempts behind a blocked OS call.
    bool BrowserShortcut::submit(std::uint64_t argSession, std::uint64_t argCurrentSession, std::uint64_t argGeneration, bool argCurrent) {
        std::lock_guard lock(memberMutex);
        if (!argCurrent || argSession == 0 || argSession > 9007199254740991ULL || argSession != argCurrentSession || argGeneration == 0 ||
            argGeneration <= memberCancelledThrough || !memberRunning || memberStopping || memberActive || memberWaiting ||
            memberAttemptedSession == argSession) {
            return false;
        }
        memberAttemptedSession = argSession;
        memberWaiting = Result{argSession, argGeneration, false};
        memberCv.notify_one();
        return true;
    }

    // Generation cancellation removes only unsent work/results; active dispatch owns an immutable local copy.
    void BrowserShortcut::cancel(std::uint64_t argThroughGeneration) {
        std::lock_guard lock(memberMutex);
        memberCancelledThrough = (std::max)(memberCancelledThrough, argThroughGeneration);
        if (memberWaiting && memberWaiting->generation <= memberCancelledThrough) {
            memberWaiting.reset();
        }
        if (memberResult && memberResult->generation <= memberCancelledThrough) {
            memberResult.reset();
        }
    }

    // Joining is deliberately not time-bounded: the plugin never calls this from a game callback or DLL teardown.
    void BrowserShortcut::stop() {
        {
            std::lock_guard lock(memberMutex);
            memberStopping = true;
            memberWaiting.reset();
            memberResult.reset();
        }
        memberCv.notify_all();
        if (memberThread.joinable()) {
            memberThread.join();
        }
    }

    // Copies checked correlation and clears the result slot for the game-thread owner.
    std::optional<BrowserShortcut::Result> BrowserShortcut::takeResult() {
        std::lock_guard lock(memberMutex);
        auto result = memberResult;
        memberResult.reset();
        return result;
    }

    // An active old-session shell action keeps every new session busy until it actually returns.
    std::string BrowserShortcut::state(std::uint64_t argSession) const {
        std::lock_guard lock(memberMutex);
        if (memberConfiguration != "ready") {
            return memberConfiguration;
        }
        if (memberActive || memberWaiting) {
            return "opening";
        }
        if (!memberRunning) {
            return "worker_unavailable";
        }
        return argSession != 0 && memberAttemptedSession == argSession ? "opening" : "ready";
    }

    // Only the opener runs off-thread. Notification schedules existing owner recovery; it never touches game/Prisma APIs.
    void BrowserShortcut::run() {
        for (;;) {
            Result request;
            {
                std::unique_lock lock(memberMutex);
                memberCv.wait(lock, [this]() { return memberStopping || memberWaiting.has_value(); });
                if (memberStopping) {
                    memberRunning = false;
                    return;
                }
                request = *memberWaiting;
                memberWaiting.reset();
                if (request.generation <= memberCancelledThrough) {
                    continue;
                }
                // Dispatch cut-off: cancellation after this claim cannot recall the OS operation.
                memberActive = true;
            }
            const auto destination = memberDestination;
            try {
                request.opened = memberOpener(destination);
            } catch (...) {
                request.opened = false;
            }
            {
                std::lock_guard lock(memberMutex);
                memberActive = false;
                if (!memberStopping && request.generation > memberCancelledThrough) {
                    memberResult = request;
                }
            }
            try {
                if (memberNotify) {
                    memberNotify();
                }
            } catch (...) {
            }
        }
    }
}
