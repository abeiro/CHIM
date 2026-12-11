// Extension turns the server started (game()->startTurn, a claim() or a followUp()) and extension Director scenes
// (game()->director()). The server never starts speech itself, so it sends RPC ext.turn or ext.director and the game
// asks once nobody else holds the floor: a short NPC turn as dialogue.extension_turn, a full NPC turn (full: true,
// API 1.13) as the player's typed line to that NPC with extension_turn, a narrator turn as a narrator generate with
// trigger kind "extension", and a Director scene as dialogue.director.scene with its moment_id. The server hands a
// turn out once, for the same load and speaker, within 120 seconds; a "busy" skip leaves it alive, so the game asks
// again. With as_player, the player's line is shown in CHIM's chat with the first request.

#pragma once

#include "features/dialogue/DirectorSceneRequest.h"
#include "features/extensions/ExtensionRpc.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    struct RpcOutcome;

    // The waiting extension turns of the plugin. Public methods are safe from any thread unless noted.
    class ExtensionTurns {
    public:
        // The server keeps a turn for 120 seconds from its push; the game stops asking a little earlier.
        static constexpr auto LIFETIME = std::chrono::seconds(115);
        // How long the game waits before it asks again after a refusal (its own or the server's "busy").
        static constexpr auto RETRY_DELAY = std::chrono::seconds(3);
        static constexpr std::size_t MAX_WAITING = 16;
        // as_player and a full turn's line, in Unicode characters as the server counts them (not bytes).
        static constexpr std::size_t MAX_AS_PLAYER_CHARACTERS = 1000;

        // Returns the shared instance. It lives for the whole process.
        static ExtensionTurns& get();

        // Game thread, from RPC ext.turn: checks argParams and keeps the turn.
        RpcOutcome accept(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush);

        // Game thread, from RPC ext.director: checks argParams (moment_id, roster, expires_in_seconds) and keeps the
        // scene until the floor is free.
        RpcOutcome acceptDirector(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush);

        // Game thread, after each player update: asks for every due turn whose floor is free. Returns at once when no
        // turn waits.
        void poll();

    private:
        // One turn waiting for the floor or for the server's answer.
        struct Turn {
            std::string                           turnId;
            std::string                           extensionId;
            LoadSession                           session;
            bool                                  narrator = false;
            std::uint32_t                         actorId = 0;
            std::int64_t                          characterId = 0;
            std::string                           asPlayer;
            bool                                  shown = false;
            // Full turn only (API 1.13): the line to send as dialogue.text and whether it may open Rechat.
            bool                                  full = false;
            std::string                           line;
            bool                                  rechat = true;
            // Director scene only: the server's moment and its cast in speaking order.
            std::string                           momentId;
            std::vector<DirectorSceneRequest::MomentActor> cast;
            // True from the request until the server answered it.
            bool                                  asked = false;
            std::chrono::steady_clock::time_point nextTry;
            std::chrono::steady_clock::time_point deadline;
        };

        ExtensionTurns() = default;

        // Keeps argTurn unless it is already waiting or too many are; the refusal otherwise.
        std::optional<RpcOutcome> keep(Turn argTurn);

        // API worker: the server answered the request for argTurnId. argStatus 202 is final; 200 with argReason
        // "busy" (or no answer) asks again later; anything else ends the turn.
        void onAnswer(const std::string& argTurnId, int argStatus, const std::string& argReason);

        std::mutex        mutex;
        std::vector<Turn> waiting;
    };
}
