// Read-only Conversation History for the master menu: the request for
// POST /api/v1/game/conversation/history, the checked server answer reduced to a safe
// display page, and the single worker thread that fetches it. One page holds at most ten
// confirmed exchanges with the person captured when the menu opened, oldest first; the
// menu owns the paging cursor and the target. It has no CommonLibSSE or game dependency,
// so it is part of chim_transport and can be checked outside Skyrim.

#pragma once

#include "features/npc/NpcDetails.h"
#include "requests.h"
#include "transport.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace chim {
    // One confirmed exchange. The player's label is always "You", so it is not kept.
    // spoken is true when the NPC reply was heard (delivery "spoken") and false when it
    // was only shown as text (delivery "presented").
    struct HistoryTurn {
        std::uint64_t turnRevision = 0;  // paging only; never sent to the page
        std::string   playerText;
        std::string   npcLabel;
        std::string   npcText;
        bool          spoken = false;
        std::vector<DisplaySegment> segments;
    };

    // One checked page. known is false when the server has no character for the target
    // (status unknown_character). nextBefore is the cursor for the next older page and is
    // present exactly when hasMore is true.
    struct HistoryPage {
        bool                         known = false;
        std::string                  status;  // has_turns, empty or unknown_character
        std::vector<HistoryTurn>     turns;   // oldest first
        bool                         hasMore = false;
        std::optional<std::uint64_t> nextBefore;
    };

    // Everything one request is fenced to. before is the cursor (absent for the newest
    // page); requestGeneration is local and never sent.
    struct HistoryRequest {
        std::string                  instanceId;
        std::string                  clientId;
        std::uint64_t                contextRevision = 0;
        std::uint32_t                loadGeneration = 0;
        std::uint32_t                rid = 0;
        ReferenceProvenance          provenance;
        std::optional<std::uint64_t> before;
        std::uint64_t                requestGeneration = 0;
    };

    // The outcome of one request; states and reasons are NPC Details' (UNKNOWN is unused,
    // an unknown character is a READY page with known false).
    struct HistoryResult {
        std::uint64_t              requestGeneration = 0;
        NpcDetailsState            state = NpcDetailsState::UNAVAILABLE;
        std::string                reason;
        std::optional<HistoryPage> page;
    };

    // What the menu page shows on its History subpage. pageIndex is 1 for the newest page
    // and counts up with each older page; the cursor itself stays native.
    struct HistoryPageView {
        NpcDetailsState            state = NpcDetailsState::IDLE;
        std::string                reason;
        std::uint64_t              request = 0;
        std::uint32_t              pageIndex = 1;
        std::optional<HistoryPage> page;
    };

    // Builds requests, checks answers and writes the page's view. Holds no state.
    class HistoryMessages {
    public:
        static constexpr auto          ROUTE = "/api/v1/game/conversation/history";
        static constexpr auto          SCHEMA = "chim.conversation_history/1";
        static constexpr std::size_t   MAX_RESPONSE_BYTES = 65536;
        static constexpr std::size_t   PAGE_SIZE = 10;
        static constexpr std::size_t   MAX_PLAYER_CODE_POINTS = 500;
        static constexpr std::size_t   MAX_NPC_CODE_POINTS = 400;
        static constexpr std::size_t   MAX_LABEL_CODE_POINTS = 256;
        static constexpr std::uint64_t MAX_REVISION = 9007199254740991ULL;

        // The exact request body, or an empty string when any fence, target or cursor field
        // is out of range (the request is then not sent).
        static std::string requestBody(const HistoryRequest& argRequest);

        // Turns one HTTP exchange into a result for argRequest. A 200 answer must have the
        // schema and exactly the documented members, echo the request's context and cursor,
        // keep the turns ascending, below the cursor and within their Unicode limits, and
        // offer an older cursor only when it moves strictly backwards; otherwise it is
        // UNAVAILABLE, so a malformed page can never trap paging.
        static HistoryResult readResponse(const HistoryRequest& argRequest, const NpcHttpResponse& argResponse);
    };

    // Fetches Conversation History on one worker thread, one request at a time, exactly
    // like NpcDetailsWorker: submit() replaces a waiting request, cancel() drops results up
    // to a generation, one finished result is kept for the game thread, and the notifier
    // must only queue game-thread work. If the loop fails, the newest uncancelled request
    // ends as UNAVAILABLE client_error and later submits are refused.
    class HistoryWorker {
    public:
        using Fetch = std::function<NpcHttpResponse(const std::string& argBody)>;

        // Total time for one exchange, including connect.
        static constexpr auto REQUEST_TIMEOUT = std::chrono::milliseconds(4000);

        // Uses the configured API base through the shared bounded HTTP client.
        HistoryWorker(std::string argApiBase, Log& argLog, std::function<void()> argNotify);
        // Uses argFetch instead of HTTP (offline checks).
        HistoryWorker(Fetch argFetch, Log& argLog, std::function<void()> argNotify);
        // Stops and joins the worker; bounded by one exchange.
        ~HistoryWorker();

        HistoryWorker(const HistoryWorker&) = delete;
        HistoryWorker& operator=(const HistoryWorker&) = delete;

        // Starts the thread; false, with a log line, when it cannot be created.
        bool start();
        // Stops the thread and waits for the exchange in flight, if any.
        void stop();

        // Any thread: replaces the waiting request. False when the worker is not running,
        // was stopped or aborted, or the request is malformed (no result follows).
        bool submit(const HistoryRequest& argRequest);

        // Any thread: no result is kept for requests up to argGeneration.
        void cancel(std::uint64_t argGeneration);

        // Any thread: removes and returns the finished result, if any.
        std::optional<HistoryResult> takeResult();

    private:
        // Worker loop: waits for a request, exchanges it and keeps its result.
        void run();
        // Recovery after the worker loop ended with an exception (thread entry only).
        void abandonAfterAbort() noexcept;
        // Calls the owner's notifier; a failure is logged and never ends the worker.
        void notifyOwner(const char* argGeneration) noexcept;
        // One HTTP exchange through the bounded client (see json_http.h).
        NpcHttpResponse httpFetch(const std::string& argBody) const;

        std::string                   memberApiBase;
        Fetch                         memberFetch;
        Log&                          memberLog;
        std::function<void()>         memberNotify;
        std::mutex                    memberMutex;
        std::condition_variable       memberCv;
        bool                          memberStopping = false;   // guarded by memberMutex
        bool                          memberRunning = false;    // guarded by memberMutex
        std::optional<HistoryRequest> memberWaiting;            // guarded by memberMutex
        std::optional<std::uint64_t>  memberActiveGeneration;   // request in flight; guarded by memberMutex
        std::optional<HistoryResult>  memberResult;             // guarded by memberMutex
        std::uint64_t                 memberCancelledUpTo = 0;  // guarded by memberMutex
        std::thread                   memberThread;
    };
}
