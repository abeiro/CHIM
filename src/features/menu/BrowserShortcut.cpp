// Parses a narrow HTTP editor address and gates the injected native browser opener.
#include "features/menu/BrowserShortcut.h"

#include <algorithm>
#include <utility>

namespace chim {
    // All supported destinations are printable ASCII, so conversion to the Windows wide API is lossless.
    // The base is http://host[:port][/path]. The scheme and host are compared in lower case; the path keeps
    // its case, because web servers such as Apache on Linux treat paths as case-sensitive.
    std::string BrowserShortcut::editorDestination(std::string_view argBase) {
        if (argBase.empty() || argBase.size() > 255 ||
            !std::all_of(argBase.begin(), argBase.end(), [](unsigned char c) { return c > 0x20 && c < 0x7F; })) {
            return {};
        }
        const auto toLower = [](std::string argText) {
            std::transform(argText.begin(), argText.end(), argText.begin(),
                           [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c); });
            return argText;
        };
        if (argBase.size() < 7 || toLower(std::string(argBase.substr(0, 7))) != "http://") {
            return {};
        }
        const auto rest = argBase.substr(7);
        const auto slash = rest.find('/');
        const auto authority = toLower(std::string(rest.substr(0, slash)));
        auto path = slash == std::string_view::npos ? std::string_view() : rest.substr(slash);
        if (!path.empty() && path.back() == '/') {
            path.remove_suffix(1);
        }
        // Every segment uses only unreserved URL characters and is never empty, "." or "..".
        auto remaining = path;
        while (!remaining.empty()) {
            remaining.remove_prefix(1); // The "/" in front of each segment.
            const auto segment = remaining.substr(0, remaining.find('/'));
            const bool validCharacters = std::all_of(segment.begin(), segment.end(), [](unsigned char c) {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '~' || c == '-';
            });
            if (segment.empty() || segment == "." || segment == ".." || !validCharacters) {
                return {};
            }
            remaining.remove_prefix(segment.size());
        }
        std::string host;
        std::string port;
        if (!authority.empty() && authority.front() == '[') {
            const auto end = authority.find(']');
            if (end == std::string::npos) {
                return {};
            }
            const auto literal = authority.substr(0, end + 1);
            // These two documented IPv6 spellings are the entire supported IPv6 surface.
            if (literal != "[::1]" && literal != "[0:0:0:0:0:0:0:1]") {
                return {};
            }
            host = "[::1]";
            if (end + 1 < authority.size()) {
                if (authority[end + 1] != ':') {
                    return {};
                }
                port = authority.substr(end + 2);
                if (port.empty()) {
                    return {};
                }
            }
        } else {
            const auto colon = authority.find(':');
            host = authority.substr(0, colon);
            if (colon != std::string::npos) {
                port = authority.substr(colon + 1);
                if (port.empty()) {
                    return {};
                }
            }
            // A host name or IPv4 address on the player's network, such as a separate server PC.
            const bool validHost = !host.empty() && host.front() != '.' && host.front() != '-' &&
                                   std::all_of(host.begin(), host.end(), [](unsigned char c) {
                                       return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
                                   });
            if (!validHost) {
                return {};
            }
            if (host == "localhost") {
                host = "127.0.0.1"; // Never resolve even this name through DNS.
            }
        }
        if (!port.empty()) {
            if (port.size() > 5 || port.front() == '0' ||
                !std::all_of(port.begin(), port.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) {
                return {};
            }
            const auto number = std::stoul(port);
            if (number > 65535) {
                return {};
            }
            if (number == 80) {
                port.clear();
            }
        }
        return "http://" + host + (port.empty() ? "" : ":" + port) + std::string(path) + "/characters";
    }

    // Keep raw configuration out of state/logs, including malformed credentials and controls.
    BrowserShortcut::BrowserShortcut(std::string_view argBase, Opener argOpener, std::function<void()> argNotify)
        : memberDestination(editorDestination(argBase)), memberOpener(std::move(argOpener)), memberNotify(std::move(argNotify)) {
        memberConfiguration = argBase.empty() ? "not_configured" : (memberDestination.empty() ? "invalid_url" : "ready");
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
