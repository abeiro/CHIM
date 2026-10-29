// The configured editor destination and one explicit opener attempt per menu session.
#pragma once

#include <cstdint>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace chim {
    class BrowserShortcut {
      public:
        using Opener = std::function<bool(const std::string&)>;
        struct Result {
            std::uint64_t session = 0;
            std::uint64_t generation = 0;
            bool opened = false;
        };

        // Checks the resolved destination once; argConfigured tells a refused address apart from none.
        // An absent or invalid destination never falls back to another URL.
        BrowserShortcut(std::string_view argDestination, bool argConfigured, Opener argOpener, std::function<void()> argNotify);
        // Test/standalone ownership only: stop joins and may wait indefinitely for an already dispatched OS call.
        // The plugin deliberately keeps this owner alive until process exit and never joins under the loader lock.
        ~BrowserShortcut();
        BrowserShortcut(const BrowserShortcut&) = delete;
        BrowserShortcut& operator=(const BrowserShortcut&) = delete;
        // Canonical http:// destination from the shared ServerUrl parser, or empty. No DNS, user information,
        // query, escapes or shell command syntax can pass.
        static std::string editorDestination(std::string_view argDestination);
        // The native owner supplies current session/context validity; repeated commands cannot reopen a tab.
        bool submit(std::uint64_t argSession, std::uint64_t argCurrentSession, std::uint64_t argGeneration, bool argCurrent);
        // Creates the single feature thread, without opening a browser or making a network request.
        bool start();
        // Drops queued work/results; an already active OS invocation cannot be recalled.
        void cancel(std::uint64_t argThroughGeneration);
        // Cancels unsent work and joins; callers must not use this on the game thread for a potentially blocked opener.
        void stop();
        // Game thread consumes only a result matching its current session/generation/context.
        std::optional<Result> takeResult();
        // Availability/busy state contains no URL; final results are applied by the native menu owner.
        std::string state(std::uint64_t argSession) const;

      private:
        // One immutable URL and correlation are copied to the opener; no game objects cross threads.
        void run();
        std::string memberDestination;
        std::string memberConfiguration;
        Opener memberOpener;
        std::function<void()> memberNotify;
        mutable std::mutex memberMutex;
        std::condition_variable memberCv;
        std::optional<Result> memberWaiting;
        std::optional<Result> memberResult;
        std::uint64_t memberCancelledThrough = 0;
        std::uint64_t memberAttemptedSession = 0;
        bool memberActive = false;
        bool memberRunning = false;
        bool memberStopping = false;
        std::thread memberThread;
    };
}
