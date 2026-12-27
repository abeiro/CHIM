// Game method "npc.relationships.get": the relationship records (RELA) of one NPC's base record, as npc.add sends
// them in npc.relationships. The server asks for them when it starts or recalculates the feelings of an NPC toward
// another NPC and has none stored, so the NPCs need not be near the player or even loaded.

#pragma once

#include "features/rpc/RpcDispatcher.h"

#include <nlohmann/json.hpp>

namespace chim {
    class RelationshipRpc {
    public:
        static constexpr auto METHOD = "npc.relationships.get";

        // Registers the method with RpcDispatcher. Called once from the plugin entry point.
        static void install();

    private:
        // Game thread (the SKSE task queue, which also runs while a menu pauses the game). params is {"plugin",
        // "base_formid"} (the NPC's base record, local to the plugin, as the server stores it) or {"plugin",
        // "refid"} (a placed reference; its base is read). Only forms are read, never an actor's live state.
        // Answers bad_params or npc_not_found, or {"base_rid", "relationships": [{rid, plugin, name, role,
        // label, family, rank}]}.
        static RpcOutcome getRelationships(const nlohmann::json& argParams);
    };
}
