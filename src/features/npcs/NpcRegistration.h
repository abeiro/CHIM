// DLL side of the server NpcRegistration: registers each NPC the player meets with one guarded POST
// /api/v1/npc/add operation per intent, bound to the confirmed load, and stores the character_id and
// binding the server returns over the WebSocket or in the operation's receipt.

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
        // Receipt of one guarded operation; the operation ID is appended.
        static constexpr auto RECEIPT_PATH = "/api/v1/npc/receipt?operation_id=";
        // The only registration protocol this client requests and accepts.
        static constexpr int REGISTRATION_PROTOCOL = 1;
        // The server's npc/add body limit; a larger body is refused before any operation is minted.
        static constexpr std::size_t MAX_BODY_BYTES = 65536;
        // Registration claims one drain pass may make.
        static constexpr int MAX_REQUESTS_PER_PASS = 16;
        // Periodic passes to wait before reading a receipt: after a 202, after an uncertain answer, and
        // after a receipt read that got no answer.
        static constexpr int RESULT_GRACE_PASSES = 5;
        static constexpr int UNCERTAIN_GRACE_PASSES = 1;
        static constexpr int RECEIPT_RETRY_PASSES = 5;
        // Periodic passes between single probe claims while the link is paused (about 30 s).
        static constexpr int LINK_PROBE_PASSES = 15;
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
        // it. A new NPC is added to AgentRegistry as UNSENT and the next drain registers it; an NPC
        // already known this session is skipped.
        static void registerActor(RE::Actor* argActor);

        // Passes every actor the game is currently processing to onActorLoaded (game thread). Used
        // after a save loads, for actors whose load event came before the plugin was listening.
        static void scanLoadedActors();

        // Handles an npc.add.result notification (socket thread). Applied only after strict validation
        // and only to the agent's own operation of the same fence in the current epoch; anything else,
        // including a legacy result without an operation block, is logged and ignored.
        static void onResult(const nlohmann::json& argData);

        // Ends a link pause and runs a non-aging drain (game thread). Called once the timeline is ready
        // after a load or new game, and after the socket reconnects, because a result lost while
        // disconnected is never delivered later; the drain reads its receipt instead.
        static void sendUnfinished();

        // The player asked to make argActor AI-driven (manual activation key, game thread): registers it if
        // needed and records a manual intent, minted with activation "manual" once any open operation of
        // the NPC settled. Any kind of actor is accepted.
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

        // True when [Npcs] AddDistance is 0 or argActor is within it of the player (game thread). Also
        // true when there is no player yet, so nothing waits on a position that cannot be measured.
        static bool isWithinAddDistance(RE::Actor* argActor);

        // Game-thread task queued by the worker: registerSettled, then checkRenames.
        static void periodicCheck();

        // Registers the waiting actors whose name settled and that are within AddDistance; drops
        // those unloaded or dead, and restarts the wait of those renamed (game thread).
        static void registerSettled();

        // Finds known NPCs near the player whose display name changed after registration, updates
        // them and records a rename intent, sent with previous_name by the drain (game thread).
        static void checkRenames();

        // One registration pass (game thread): local settles and intent drops, then up to
        // MAX_REQUESTS_PER_PASS mints, POSTs and receipt reads, fairly after the last claimed rid.
        // argPeriodic is true only from periodicCheck: only that pass ages waiting operations and
        // advances the link probe.
        static void drain(bool argPeriodic);
    };
}
