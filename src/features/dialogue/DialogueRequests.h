// Sends the player's typed lines to the server as dialogue.request. Until a real listener policy
// exists, the nearest NPC the plugin manages answers. The reply comes back through
// DialogueResults (message_available, then GET /api/v1/messages/{id}).

#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <string>

namespace chim {
    // Builds and sends dialogue requests. Every method runs on the game's main thread.
    class DialogueRequests {
    public:
        static constexpr auto REQUEST_PATH = "/api/v1/dialogue/request";
        // Farthest an NPC can be and still answer, in game units (about 15 metres).
        static constexpr float MAX_LISTENER_DISTANCE = 1024.0f;
        // routing.source: names this routing rule for the server's records.
        static constexpr auto ROUTING_SOURCE = "chim4_nearest_npc";
        // A conversation (chain_id) ends after this long without a player line.
        static constexpr auto CHAIN_IDLE_TIMEOUT = std::chrono::minutes(5);

        // Sends argText as said by the player to the nearest NPC. When nobody can answer, or the server
        // does not yet know which save is played, the chat shows why and nothing is sent.
        static void sendPlayerLine(const std::string& argText);

        // Name of the NPC who would answer now, or a short reason why nobody would.
        static std::string describeTarget();

        // Ends the current conversation, so the next line starts a new chain_id. Called when a save loads.
        static void resetChain();

    private:
        // Nearest living, loaded NPC of a managed kind within MAX_LISTENER_DISTANCE, or nullptr.
        static RE::Actor* nearestListener();

        // actors.present and actors.companions: managed-kind actors around the player with their distance.
        static nlohmann::json actorsAround();

        // location: the player's location name and cell.
        static nlohmann::json location();

        // Current conversation: a new chain starts when the listener changes. Game thread only.
        static inline std::string chainId;
        static inline RE::FormID  chainListener = 0;
        static inline std::chrono::steady_clock::time_point lastLineTime;
    };
}
