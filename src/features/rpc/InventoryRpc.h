// Game method "actor.inventory.get": finds the actor the server names and returns its inventory.
// The reading itself is ActorInventory's; this file only turns the call into it and back into JSON.

#pragma once

#include "features/rpc/RpcDispatcher.h"
#include "features/saves/SaveSync.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>

namespace chim {
    // Registers and answers actor.inventory.get.
    class InventoryRpc {
    public:
        static constexpr auto METHOD = "actor.inventory.get";

        // Registers the method with RpcDispatcher. Called once from the plugin entry point.
        static void install();

        // True when argParams is exactly the origin form of the call: {"rid", "origin"}, the rid as 8
        // uppercase hexadecimal digits and the origin with exactly its seven fields, each well formed.
        // Only checks the JSON: it reads no game state and changes nothing, so any thread may call it.
        static bool validOriginRequest(const nlohmann::json& argParams);

    private:
        // Game thread. Without an "origin" key, params is {"plugin", "refid"} (refid local to the
        // plugin, as the server stores actors) or {"rid"} for a runtime FF reference, and the answer is
        // bad_params, actor_not_found, or the actor with its items, gold and truncated.
        // With an "origin" key (even null) the call is strict: params must pass validOriginRequest(), the
        // origin must name the load confirmed now, and the answer adds the original origin, capture_seq
        // and captured_gamets, or fails with bad_params, stale_load, actor_not_found, busy,
        // sequence_exhausted or internal_error.
        static RpcOutcome getInventory(const nlohmann::json& argParams);

        // Game thread. The strict form of getInventory(), taken whenever params has an "origin" key. The
        // origin and rid are echoed exactly as received; nothing later replaces them.
        static RpcOutcome getOriginInventory(const nlohmann::json& argParams);

        // Game thread. The confirmed load of the ready epoch when its playthrough_id, load_generation
        // and client_load_id are exactly those of argOrigin (already validated); empty otherwise.
        static std::optional<ConfirmedLoadOrigin> confirmedLoadOf(const nlohmann::json& argOrigin);

        // Game thread. The current game time in gamets, sampled once from the calendar; empty when the
        // calendar is missing or its value cannot be a nonnegative signed 64-bit gamets.
        static std::optional<std::int64_t> captureGamets();
    };
}
