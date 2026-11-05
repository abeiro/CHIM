// Sends the player's typed lines to the server as dialogue.request. Until a real listener policy
// exists, the NPC under the crosshair answers, or else the nearest NPC the plugin manages. The reply comes back through
// DialogueResults (message_available, then GET /api/v1/messages/{id}).

#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace chim {
    // The NPC chosen to answer a line, kept from the moment the player starts speaking (push-to-talk)
    // until the words are known, so they reach that NPC in that game or nobody.
    struct DialogueTarget {
        RE::FormID  listenerId = 0;
        std::string listenerName;
        std::string playthroughId;
        // LoadEpoch::ready() when the target was chosen; the line is dropped once another load began.
        std::uint64_t originEpoch = 0;
        // routing.reason: "crosshair" or "nearest".
        const char* reason = "nearest";
    };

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
        // does not yet know which save is played, the chat shows why and nothing is sent. Returns true
        // only when the request was queued for the server (not that the server answered).
        static bool sendPlayerLine(const std::string& argText);

        // Name of the NPC who would answer now, or a short reason why nobody would.
        static std::string describeTarget();

        // The NPC who would answer a line now, chosen like sendPlayerLine does. Nothing when the
        // timeline is not ready or nobody can listen; argProblem then says why, for the player.
        static std::optional<DialogueTarget> prepareTarget(std::string& argProblem);

        // Sends argText (input_mode "voice") to argTarget, chosen earlier by prepareTarget. Returns false,
        // sending nothing, when another game is loaded or that NPC can no longer listen: the line is
        // never given to a different NPC.
        static bool sendPlayerLine(const std::string& argText, const DialogueTarget& argTarget);

        // The player pressed Cancel reply: stops any line being spoken and asks the server to drop every
        // pending reply to the player (POST /api/v1/dialogue/cancel). Game thread.
        static void cancelReplies();

        // Push-to-talk key down: asks the server, like cancelReplies() but without a chat line, to drop
        // every pending reply to the player (reason "push_to_talk"). Raises the DialogueResults reply
        // fence first; the server's 200, or a later accepted line or cancel, drops it. Local voices are
        // silenced by the push-to-talk hold, not here. Game thread; never waits.
        static void cancelRepliesForMicrophone();

    private:
        // Queues POST /api/v1/dialogue/cancel with argReason. A 200 releases DialogueResults' reply
        // fence up to argTicket; any other answer leaves it up (logged). argOriginEpoch is the
        // non-zero ready epoch the caller read once; a newer load withdraws the queued cancel.
        static void postCancel(const char* argReason, std::uint64_t argTicket, std::uint64_t argOriginEpoch);

        // Builds the dialogue.request for argText from the player to argListener, queues it and, once
        // queued, shows it in the chat. argOriginEpoch is the non-zero ready epoch the caller checked,
        // carried into the queue and the answer. Returns whether the request was queued.
        static bool sendTo(RE::Actor* argListener, const char* argReason, const std::string& argText, const char* argInputMode,
            std::uint64_t argOriginEpoch);

        // The NPC under the crosshair when it can listen, else the nearest one; nullptr when nobody can.
        // argReason becomes "crosshair" or "nearest" (routing.reason).
        static RE::Actor* chooseListener(const char*& argReason);

        // Nearest living, loaded NPC of a managed kind within MAX_LISTENER_DISTANCE, or nullptr.
        static RE::Actor* nearestListener();

        // actors.present and actors.companions: managed-kind actors around the player with their distance.
        static nlohmann::json actorsAround();

        // location: the player's surroundings from WorldObservation, as ContextEvents::locationJson writes
        // them; unknown keys are left out (game thread).
        static nlohmann::json location();
    };
}
