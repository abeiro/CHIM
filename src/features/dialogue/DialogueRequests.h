// Sends the player's typed lines to the server as dialogue.request. Until a real listener policy
// exists, the NPC under the crosshair answers, or else the nearest NPC the plugin manages. The reply comes back through
// DialogueResults (message_available, then GET /api/v1/messages/{id}).

#pragma once

#include <nlohmann/json.hpp>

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
        static constexpr auto CANCEL_PATH = "/api/v1/dialogue/cancel";

        // Sends argText as said by the player to the NPC under the crosshair, or else the nearest NPC.
        // When nobody can answer, or the server
        // does not yet know which save is played, the chat shows why and nothing is sent.
        static void sendPlayerLine(const std::string& argText);

        // Name of the NPC who would answer now, or a short reason why nobody would.
        static std::string describeTarget();

        // The player pressed Cancel reply: stops any line being spoken and asks the server to drop every
        // pending reply to the player (POST /api/v1/dialogue/cancel). Game thread.
        static void cancelReplies();

    private:
        // The NPC under the crosshair when it can listen, else the nearest one; nullptr when nobody can.
        // argReason becomes "crosshair" or "nearest" (routing.reason).
        static RE::Actor* chooseListener(const char*& argReason);

        // Nearest living, loaded NPC of a managed kind within MAX_LISTENER_DISTANCE, or nullptr.
        static RE::Actor* nearestListener();

        // actors.present and actors.companions: managed-kind actors around the player with their distance.
        static nlohmann::json actorsAround();

        // location: the player's location name and cell.
        static nlohmann::json location();
    };
}
