// Read-only selected NPC diary messages and bounded worker, following the History feature lifecycle.
#pragma once
#include "features/npc/NpcDetails.h"
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
namespace chim {
    // One complete saved interpretation; IDs and revision stay native-owned for paging.
    struct DiaryPage {
        std::string status;
        std::optional<bool> enabled;
        std::optional<std::uint64_t> revision;
        std::string entryId;
        std::string text;
        bool edited = false;
        bool hasMore = false;
        std::optional<std::string> older;
    };
    // Exact current context and captured placed reference; cursor is never accepted from JS.
    struct DiaryRequest {
        std::string instanceId, clientId;
        std::uint64_t contextRevision = 0;
        std::uint32_t loadGeneration = 0, rid = 0;
        ReferenceProvenance provenance;
        std::optional<std::string> before;
        std::optional<std::uint64_t> expectedRevision;
        std::uint64_t requestGeneration = 0;
    };
    // One slot's checked answer, correlated only by the native request generation.
    struct DiaryResult {
        std::uint64_t requestGeneration = 0;
        NpcDetailsState state = NpcDetailsState::UNAVAILABLE;
        std::string reason;
        std::optional<DiaryPage> page;
    };
    // Native page state; the public snapshot omits IDs, revisions and cursors.
    struct DiaryPageView {
        NpcDetailsState state = NpcDetailsState::IDLE;
        std::string reason;
        std::uint64_t request = 0;
        std::uint32_t pageIndex = 1;
        std::optional<DiaryPage> page;
    };
    class DiaryMessages {
      public:
        static constexpr auto ROUTE = "/api/v1/game/character/diary/read";
        static constexpr auto SCHEMA = "chim.character_diary/1";
        static constexpr std::size_t MAX_RESPONSE_BYTES = 65536;
        // Closed request; malformed context, cursor pairs and physical provenance are refused.
        static std::string requestBody(const DiaryRequest& argRequest);
        // Strict bounded response; full entry or a refusal, never a shortened prefix.
        static DiaryResult readResponse(const DiaryRequest& argRequest, const NpcHttpResponse& argResponse);
    };
    // One independent fixed-route worker, using the existing History cancellation/recovery pattern.
    class DiaryWorker {
      public:
        using Fetch = std::function<NpcHttpResponse(const std::string& argBody)>;

        // Total time for one exchange, including connect.
        static constexpr auto REQUEST_TIMEOUT = std::chrono::milliseconds(4000);

        // Uses the configured API base through the shared bounded HTTP client.
        DiaryWorker(std::string argApiBase, Log& argLog, std::function<void()> argNotify);
        // Uses argFetch instead of HTTP (offline checks).
        DiaryWorker(Fetch argFetch, Log& argLog, std::function<void()> argNotify);
        // Stops and joins the worker; bounded by one exchange.
        ~DiaryWorker();

        DiaryWorker(const DiaryWorker&) = delete;
        DiaryWorker& operator=(const DiaryWorker&) = delete;

        // Starts the thread; false, with a log line, when it cannot be created.
        bool start();
        // Stops the thread and waits for the exchange in flight, if any.
        void stop();

        // Any thread: replaces the waiting request. False when the worker is not running,
        // was stopped or aborted, or the request is malformed (no result follows).
        bool submit(const DiaryRequest& argRequest);

        // Any thread: no result is kept for requests up to argGeneration.
        void cancel(std::uint64_t argGeneration);

        // Any thread: removes and returns the finished result, if any.
        std::optional<DiaryResult> takeResult();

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
        std::optional<DiaryRequest> memberWaiting;           // guarded by memberMutex
        std::optional<std::uint64_t> memberActiveGeneration; // request in flight; guarded by memberMutex
        std::optional<DiaryResult> memberResult;             // guarded by memberMutex
        std::uint64_t memberCancelledUpTo = 0;               // guarded by memberMutex
        std::thread memberThread;
    };
}
