// DLL side of the server NpcRegistration: registers each NPC the player meets with POST
// /api/v1/npc/add and stores the character_id the server returns over the WebSocket.

#pragma once

#include "core/AgentRegistry.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstddef>
#include <optional>

namespace chim {
    // Turns game actors into agents and keeps their server registration up to date.
    class NpcRegistration {
    public:
        static constexpr auto ADD_PATH = "/api/v1/npc/add";
        static constexpr std::size_t MAX_NAME_LENGTH = 255;
        static constexpr std::size_t MAX_DETAIL_LENGTH = 128;
        // npc.add fields for the NPC's voice (voice type editor ID and its rid). Names agreed with CHEVO.
        static constexpr auto VOICE_FIELD = "voice_id";
        static constexpr auto VOICE_TYPE_FIELD = "voice_type_rid";
        // npc.add fields of an FF (run-time) actor's nearest base record from a plugin. Names agreed with CHEVO.
        static constexpr auto TEMPLATE_RID_FIELD = "template_rid";
        static constexpr auto TEMPLATE_PLUGIN_FIELD = "template_plugin";
        // npc.add field sent when a registered NPC's display name changed (RealNames Extended renames
        // generic NPCs): the name the server knew it by. The new name is in "name".
        static constexpr auto PREVIOUS_NAME_FIELD = "previous_name";
        // npc.add activation: "manual" when the player asked for it (the server then always activates).
        static constexpr auto ACTIVATION_FIELD = "activation";
        static constexpr auto MANUAL_ACTIVATION = "manual";

        // Upper bound on actors waiting to be registered; more are not remembered until a slot frees,
        // and are found again by the next save load scan or interaction.
        static constexpr std::size_t MAX_PENDING_ACTORS = 256;
        // How often waiting actors are checked again and nearby NPCs are checked for a new name.
        static constexpr auto PERIODIC_CHECK_INTERVAL = std::chrono::seconds(2);

        // An actor's 3D was loaded (game thread). A new NPC is remembered and registered later, once
        // its name has not changed for [Npcs] NameSettleSeconds and it is within [Npcs] AddDistance.
        // With both limits off this is registerActor.
        static void onActorLoaded(RE::Actor* argActor);

        // Registers argActor now, at any distance (game thread): the player or a game event involves
        // it. A new NPC is added to AgentRegistry and npc.add is queued; an NPC already known this
        // session is skipped.
        static void registerActor(RE::Actor* argActor);

        // Passes every actor the game is currently processing to onActorLoaded (game thread). Used
        // after a save loads, for actors whose load event came before the plugin was listening.
        static void scanLoadedActors();

        // Handles an npc.add.result notification (socket thread): stores managed, rejected or failed
        // in AgentRegistry, matched by npc.rid.
        static void onResult(const nlohmann::json& argData);

        // Sends npc.add for every agent without a result (game thread). Called once the timeline is
        // ready after a load or new game, and after the socket reconnects, because a result lost
        // while disconnected is never delivered later.
        static void sendUnfinished();

        // The player asked to make argActor AI-driven (manual activation key, game thread): registers it if
        // needed and sends npc.add with activation "manual". Any kind of actor is accepted.
        static void activateManually(RE::Actor* argActor);

        // Starts the worker that, every PERIODIC_CHECK_INTERVAL, queues periodicCheck on the game
        // thread. Call once, while the plugin loads.
        static void startPeriodicCheck();

        // Forgets the actors waiting to be registered (game thread), before another game starts.
        static void clearPending();

        // True when argActor is a kind of actor the plugin manages, by the [Npcs] keyword and race
        // lists in chim.ini (game thread).
        static bool isAllowedKind(RE::Actor* argActor);

    private:
        // Reads the fields npc.add needs from argActor (game thread). argAnyKind skips the [Npcs] kind
        // policy (manual activation). Returns nothing for the player, dead or nameless actors, and
        // plugin actors whose plugin is not loaded. Actors created at run time (FF prefix) have no
        // plugin; their nearest base record from a plugin is read as the template instead.
        static std::optional<Agent> readActor(RE::Actor* argActor, bool argAnyKind);

        // Adds argAgent to AgentRegistry and returns true when it is new. A runtime (FF) rid seen
        // again under another name is a new actor that reuses the FormID, so it counts as new too.
        static bool remember(const Agent& argAgent);

        // Socket thread: stores npc.add.result active and activation_reason, and tells the player the
        // outcome of a manual activation.
        static void reportActivation(const nlohmann::json& argNpc, const std::string& argRid);

        // True when [Npcs] AddDistance is 0 or argActor is within it of the player (game thread). Also
        // true when there is no player yet, so nothing waits on a position that cannot be measured.
        static bool isWithinAddDistance(RE::Actor* argActor);

        // Game-thread task queued by the worker: registerSettled, then checkRenames.
        static void periodicCheck();

        // Registers the waiting actors whose name settled and that are within AddDistance; drops
        // those unloaded or dead, and restarts the wait of those renamed (game thread).
        static void registerSettled();

        // Finds known NPCs near the player whose display name changed after registration, updates
        // them and sends npc.add again with previous_name (game thread).
        static void checkRenames();

        // Queues npc.add for argAgent and records SENT, or UNSENT again when it cannot be sent.
        // argPreviousName, when set, is sent as previous_name: the NPC was renamed.
        static void send(const Agent& argAgent, const std::string& argPreviousName = {});
    };
}
