// The courier that collects the letters the player writes to Background Life NPCs. The server asks
// with "bgl.letter.collect" for every letter waiting, and repeats the call with the same request_id
// until it answers collected or failed. One trip takes all the letters it names and their fee: the
// courier charges the player's gold, as much of the fee as the player has, and the server then lets
// the letters travel. A trip is remembered by its load session and request_id, so a repeated call
// gets the first answer instead of charging twice. The server reads an unknown method as a game
// without a courier and sends the letters anyway, free. Game thread only. The design is in
// docs/design/bgl-letters.md.

#pragma once

#include "features/rpc/RpcDispatcher.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace chim {
    // Registers and answers bgl.letter.collect.
    class BglLetterCourier {
    public:
        static constexpr auto COLLECT_METHOD = "bgl.letter.collect";
        // Most letters one trip carries, and the longest texts a call may send.
        static constexpr std::size_t MAX_LETTERS = 20;
        static constexpr std::size_t MAX_ID = 64;
        static constexpr std::size_t MAX_NAME = 120;
        // Most gold one trip may ask, which is far above any fee the server allows.
        static constexpr std::int64_t MAX_FEE = 1'000'000;
        // Trips remembered for repeated calls; the oldest are forgotten first.
        static constexpr std::size_t REMEMBERED_TRIPS = 64;

        // The one instance for the process.
        static BglLetterCourier& get();

        // Registers bgl.letter.collect with RpcDispatcher. Called once from the plugin entry point.
        static void install();

    private:
        // One trip's answer, kept for the calls that repeat its request_id in the same load.
        struct Trip {
            std::string sessionId;
            std::string requestId;
            std::string state;
            std::vector<std::int64_t> letterIds;
            std::int64_t charged = 0;
        };

        BglLetterCourier() = default;

        // params {playthrough_id, session_id, request_id, courier_name, player_name, fee, letters}:
        // answers the same scope with state pending, collected or failed and the letter_ids collected.
        // Errors: bad_params, wrong_session.
        static RpcOutcome collect(const nlohmann::json& argParams);

        // Charges the fee and notes the trip as collected; pending while the player cannot meet a
        // courier now (in combat, dead, or the game is paused or in a menu).
        Trip startTrip(const std::string& argSessionId, const std::string& argRequestId, const std::string& argCourierName,
            std::int64_t argFee, std::vector<std::int64_t> argLetterIds);

        // The trip of this session and request_id, or nullptr.
        const Trip* findTrip(const std::string& argSessionId, const std::string& argRequestId) const;

        // Keeps argTrip, forgetting the oldest when the list is full.
        void remember(Trip argTrip);

        // Touched only on the game thread.
        std::deque<Trip> trips;
    };
}
