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
        // npc.add activation: "manual" when the player asked for it (the server then always activates).
        static constexpr auto ACTIVATION_FIELD = "activation";
        static constexpr auto MANUAL_ACTIVATION = "manual";

        // Upper bound on far actors waiting to come within [Npcs] AddDistance; more are not remembered
        // until a slot frees, and are found again by the next save load scan or interaction.
        static constexpr std::size_t MAX_DEFERRED_ACTORS = 256;
        // How often the waiting far actors are measured again.
        static constexpr auto DEFERRED_RECHECK_INTERVAL = std::chrono::seconds(2);

        // An actor's 3D was loaded (game thread). An actor farther from the player than [Npcs]
        // AddDistance is remembered and registered later, once it comes within that distance;
        // otherwise this is registerActor.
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

        // Starts the worker that, every DEFERRED_RECHECK_INTERVAL, queues a game-thread check of the far
        // actors onActorLoaded remembered. Does nothing when AddDistance is 0 (no limit). Call once,
        // while the plugin loads.
        static void startDeferredRecheck();

        // Forgets the far actors waiting to come closer (game thread), before another game starts.
        static void clearDeferred();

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

        // Game-thread task queued by the recheck worker: registers the waiting actors now within
        // AddDistance and drops those unloaded or dead.
        static void recheckDeferred();

        // Queues npc.add for argAgent and records SENT, or UNSENT again when it cannot be sent.
        static void send(const Agent& argAgent);
    };
}
