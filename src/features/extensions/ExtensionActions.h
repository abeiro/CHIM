// Extension actions that run in game (docs/extensions/game-api.md, "Actions run in game"). The server sends RPC
// ext.action after its handler ran; chim.dll calls the global <script>.OnChimAction(requestId, action, actor,
// target, value, argsJson) the manifest names. The script answers with CHIM_API.CompleteRequest within 15 seconds
// of real time, or the request expires. Either way the result goes to the server once:
// POST /api/v1/extensions/action-result, where the extension.action.completed hook runs.

#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace chim {
    struct RpcOutcome;

    // The open extension action requests of the plugin. Public methods are safe from any thread unless noted.
    class ExtensionActions {
    public:
        static constexpr auto RESULT_PATH = "/api/v1/extensions/action-result";
        static constexpr auto HANDLER_FUNCTION = "OnChimAction";
        static constexpr auto ANSWER_TIME = std::chrono::seconds(15);
        static constexpr std::size_t MAX_OPEN = 32;
        static constexpr std::size_t MAX_DETAIL_BYTES = 200;
        static constexpr std::size_t MAX_REQUEST_ID_BYTES = 64;

        // Returns the shared instance. It lives for the whole process; its timer starts on first use.
        static ExtensionActions& get();

        // Game thread, from RPC ext.action: checks argParams, calls the script and opens the request.
        RpcOutcome dispatch(const nlohmann::json& argParams);

        // CHIM_API.CompleteRequest: reports the open request argRequestId once. False for an unknown, finished or
        // expired request, or a bad status.
        bool complete(const std::string& argRequestId, const std::string& argStatus, const std::string& argDetail);

        // Any thread, when a load begins: open requests of the old load are reported as expired.
        void onGameEnding();

    private:
        // One request waiting for CompleteRequest.
        struct Request {
            std::string                           requestId;
            std::string                           extension;
            std::string                           action;
            std::uint64_t                         epoch = 0;
            std::chrono::steady_clock::time_point deadline;
        };

        ExtensionActions() = default;

        // Timer thread: reports each request whose deadline passed as expired.
        void runTimer(std::stop_token argStop);

        // Posts one result. Any thread.
        static void postResult(const Request& argRequest, const std::string& argStatus, const std::string& argDetail);

        std::mutex                  mutex;
        std::condition_variable_any wakeUp;
        std::vector<Request>        open;
        std::jthread                timer;
    };
}
