// Read-only selected NPC learned messages and bounded worker, following the History feature lifecycle.
#pragma once
#include "features/npc/NpcDetails.h"
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
namespace chim {
    // One complete stored learned note; IDs and revision stay native-owned for paging.
    struct LearnedPage {
        std::string status;
        std::optional<bool> enabled;
        std::optional<std::uint64_t> revision;
        std::optional<std::uint64_t> epoch;
        std::string sourceRole;
        std::optional<std::string> sourceQuote;
        std::string entryId;
        std::string text;
        bool edited = false;
        bool hasMore = false;
        std::optional<std::string> older;
    };
    // Exact current context and captured placed reference; cursor is never accepted from JS.
    struct LearnedRequest {
        std::string instanceId, clientId;
        std::uint64_t contextRevision = 0;
        std::uint32_t loadGeneration = 0, rid = 0;
        ReferenceProvenance provenance;
        std::optional<std::string> before;
        std::optional<std::uint64_t> expectedRevision;
        std::optional<std::uint64_t> expectedEpoch;
        std::uint64_t characterId = 0;
        std::uint64_t requestGeneration = 0;
    };
    // One slot's checked answer, correlated only by the native request generation.
    struct LearnedResult {
        std::uint64_t requestGeneration = 0;
        NpcDetailsState state = NpcDetailsState::UNAVAILABLE;
        std::string reason;
        std::optional<LearnedPage> page;
    };
    // Native page state; the public snapshot omits IDs, revisions and cursors.
    struct LearnedPageView {
        NpcDetailsState state = NpcDetailsState::IDLE;
        std::string reason;
        std::uint64_t request = 0;
        std::uint32_t pageIndex = 1;
        std::optional<LearnedPage> page;
    };
    class LearnedMessages {
      public:
        static constexpr auto ROUTE = "/api/v1/game/character/learned/read";
        static constexpr auto SCHEMA = "chim.character_learned/1";
        static constexpr std::size_t MAX_RESPONSE_BYTES = 65536;
        // Closed request; malformed context, cursor pairs and physical provenance are refused.
        static std::string requestBody(const LearnedRequest& argRequest);
        // Strict bounded response; full entry or a refusal, never a shortened prefix.
        static LearnedResult readResponse(const LearnedRequest& argRequest, const NpcHttpResponse& argResponse);
    };
    // One independent fixed-route worker, using the existing History cancellation/recovery pattern.
    class LearnedWorker {
      public:
        using Fetch = std::function<NpcHttpResponse(const std::string& argBody)>;

        // Total time for one exchange, including connect.
        static constexpr auto REQUEST_TIMEOUT = std::chrono::milliseconds(4000);

        // Uses the configured API base through the shared bounded HTTP client.
        LearnedWorker(std::string argApiBase, Log& argLog, std::function<void()> argNotify);
        // Uses argFetch instead of HTTP (offline checks).
        LearnedWorker(Fetch argFetch, Log& argLog, std::function<void()> argNotify);
        // Stops and joins the worker; bounded by one exchange.
        ~LearnedWorker();

        LearnedWorker(const LearnedWorker&) = delete;
        LearnedWorker& operator=(const LearnedWorker&) = delete;

        // Starts the thread; false, with a log line, when it cannot be created.
        bool start();
        // Stops the thread and waits for the exchange in flight, if any.
        void stop();

        // Any thread: replaces the waiting request. False when the worker is not running,
        // was stopped or aborted, or the request is malformed (no result follows).
        bool submit(const LearnedRequest& argRequest);

        // Any thread: no result is kept for requests up to argGeneration.
        void cancel(std::uint64_t argGeneration);

        // Any thread: removes and returns the finished result, if any.
        std::optional<LearnedResult> takeResult();

      private:
        // Worker loop: waits for a request, exchanges it and keeps its result.
        void run();
        // Recovery after the worker loop ended with an exception (thread entry only).
        void abandonAfterAbort() noexcept;
        // Calls the owner's notifier; a failure is logged and never ends the worker.
        void notifyOwner(const char* argGeneration) noexcept;
        // One HTTP exchange through the bounded client (see json_http.h).
        NpcHttpResponse httpFetch(const std::string& argBody) const;

        std::string memberApiBase;
        Fetch memberFetch;
        Log& memberLog;
        std::function<void()> memberNotify;
        std::mutex memberMutex;
        std::condition_variable memberCv;
        bool memberStopping = false;                         // guarded by memberMutex
        bool memberRunning = false;                          // guarded by memberMutex
        std::optional<LearnedRequest> memberWaiting;         // guarded by memberMutex
        std::optional<std::uint64_t> memberActiveGeneration; // request in flight; guarded by memberMutex
        std::optional<LearnedResult> memberResult;           // guarded by memberMutex
        std::uint64_t memberCancelledUpTo = 0;               // guarded by memberMutex
        std::thread memberThread;
    };
}
