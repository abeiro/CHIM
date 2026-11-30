// Game calls of Background Life's real economy. "bgl.merchant.get" finds an NPC's vendor faction and
// reads what its merchant container holds, so the server can offer real goods at real prices.
// "bgl.merchant.list" lists every merchant the game knows, loaded or not, with where it lives, so the
// server can keep a catalog of who sells where.
// "bgl.transfer" carries out one deal the server already decided and priced: a wage, a sale to the
// market or to a merchant, or a purchase from a merchant. It moves the item first and the gold second,
// reads every stack it touches before and after each step, and undoes the item when no gold moved.
// Game thread only. The design is in docs/design/bgl-economy.md.

#pragma once

#include "features/rpc/RpcDispatcher.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>

namespace chim {
    // Registers and answers bgl.merchant.get and bgl.transfer.
    class BglEconomyRpc {
    public:
        static constexpr auto MERCHANT_METHOD = "bgl.merchant.get";
        static constexpr auto TRANSFER_METHOD = "bgl.transfer";
        static constexpr auto LIST_METHOD = "bgl.merchant.list";
        // Merchants one bgl.merchant.list answer lists when the call names no limit, and the most it may ask for.
        static constexpr std::size_t DEFAULT_LIST_LIMIT = 300;
        static constexpr std::size_t MAX_LIST_LIMIT = 500;
        // Most stacks of a merchant container one answer lists.
        static constexpr std::size_t MERCHANT_ITEM_LIMIT = 200;
        // Most units of one item and most gold one transfer moves.
        static constexpr std::int32_t MAX_ITEM_COUNT = 100;
        static constexpr std::int32_t MAX_GOLD = 100000;
        // Transfers remembered by id, so a repeated call answers the first outcome instead of moving twice.
        static constexpr std::size_t REMEMBERED_TRANSFERS = 256;
        static constexpr std::size_t MAX_TRANSFER_ID = 64;

        // Registers both methods with RpcDispatcher. Called once from the plugin entry point.
        static void install();

    private:
        // params {actor}: answers the vendor faction, its hours and flags, and the container's items and
        // gold. Errors: bad_params, actor_not_found, not_a_merchant.
        static RpcOutcome getMerchant(const nlohmann::json& argParams);

        // params {limit?, offset?}: every actor reference the game holds whose vendor faction has a merchant
        // container, ordered by FormID, one page at a time. Errors: bad_params.
        static RpcOutcome listMerchants(const nlohmann::json& argParams);

        // params {transfer_id, actor, merchant?, give?, take?, gold}: see docs/design/bgl-economy.md for
        // the accepted shapes and the error codes.
        static RpcOutcome transfer(const nlohmann::json& argParams);
    };
}
