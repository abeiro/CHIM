// The game side of NPC plan steps that the schedule slot cannot carry: follow_player, approach and give.
// The server's npc-plan worker sends npc_plan.step.apply with a step's operation token, then polls
// npc_plan.step.status until it answers "done" or "failed", and ends it with npc_plan.step.release.
// approach and give walk the NPC to a named actor near it (or the player) on the shared approach offset
// (ActorApproach, purpose Plan); arrival is measured here on each status call. give then hands over an
// item the NPC carries, or a written note named with its title (BglLetterNotes keeps its text), and is
// done once the recipient holds it. follow_player queues the CHIM Follow order (CompanionOrders::queuePlanFollow)
// and is done once that order applies. A player follower is refused (player_teammate). Steps live only in
// memory, one per token, and a load drops them all. Everything runs on the game thread.
// See server/managers/NpcPlanManager/README.md.

#pragma once

#include "core/LoadEpoch.h"
#include "features/rpc/RpcDispatcher.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace chim {
    // Answers npc_plan.step.apply, npc_plan.step.status and npc_plan.step.release.
    class NpcPlanRpc {
    public:
        static constexpr auto APPLY_METHOD = "npc_plan.step.apply";
        static constexpr auto STATUS_METHOD = "npc_plan.step.status";
        static constexpr auto RELEASE_METHOD = "npc_plan.step.release";
        // The most steps held at once; a plan runs one step at a time, so this covers many NPCs.
        static constexpr std::size_t MAX_STEPS = 32;
        // How far from the NPC, in game units, a named target is looked for.
        static constexpr float TARGET_RANGE = 4096.0f;
        // approach is done this close to its target; give hands over this close.
        static constexpr float APPROACH_DISTANCE = 300.0f;
        static constexpr float GIVE_DISTANCE = 350.0f;
        // The action id CHIM_Helpers.PlanApproach passes to beginApproachIssue.
        static constexpr auto WALK_ACTION = "npc_plan";
        // A walk whose slot was lost is asked for again after this long; one whose helper still holds the
        // slot without having issued (a seated NPC stands up first) is given HELPER_LIMIT.
        static constexpr std::chrono::seconds REISSUE_INTERVAL{3};
        static constexpr std::chrono::seconds HELPER_LIMIT{30};
        // An issued walk whose NPC has not closed STALL_PROGRESS game units for STALL_LIMIT is asked for again.
        static constexpr std::chrono::seconds STALL_LIMIT{15};
        static constexpr float STALL_PROGRESS = 64.0f;
        // The longest a note or item hand-over may take to show in the recipient's inventory.
        static constexpr std::chrono::seconds HANDOVER_LIMIT{10};

        // The one instance for the process.
        static NpcPlanRpc& get();

        // Registers the three calls as bound game-thread tasks. Called once from the plugin entry point.
        static void installRpc();

        // Game thread, kNewGame and kPostLoadGame: drops every step of the old load and lets their walks go.
        void onGameStarted();

    private:
        enum class Kind : std::uint8_t { FOLLOW_PLAYER, APPROACH, GIVE };
        enum class State : std::uint8_t { WALKING, HANDING_OVER, QUEUED, DONE, FAILED };

        // One step the server applied: its token, load, NPC, target and what it hands over.
        struct Step {
            std::string token;
            LoadSession session;
            Kind kind = Kind::APPROACH;
            RE::ObjectRefHandle actor;
            RE::FormID actorId = 0;
            RE::ObjectRefHandle target;
            RE::FormID targetId = 0;
            std::string itemName;
            RE::FormID itemId = 0;
            std::int32_t count = 0;
            std::string noteTitle;
            std::string noteBody;
            State state = State::WALKING;
            std::string reason;
            std::chrono::steady_clock::time_point lastIssue;
            // The distance to the target when the walk was last issued or last closed in.
            float issueDistance = -1.0f;
            std::chrono::steady_clock::time_point handedAt;
            // The recipient's count of the item before the hand-over, to see it arrive.
            std::int32_t recipientBefore = 0;
        };

        NpcPlanRpc() = default;

        // params: playthrough_id, session_id, operation_token, actor, kind, and for approach and give target_name,
        // for give item {name, count} or note {title, body}. The same token answers its step unchanged.
        static RpcOutcome apply(const nlohmann::json& argParams);

        // params: playthrough_id, session_id, operation_token. Moves the step on and answers its state.
        static RpcOutcome status(const nlohmann::json& argParams);

        // params: playthrough_id, session_id, operation_token. Lets the step's walk go and forgets it.
        static RpcOutcome release(const nlohmann::json& argParams);

        // Checks the NPC, the target and the walk once, and moves the step on: walking, handing over, done or failed.
        void advance(Step& argStep);

        // Asks for the approach offset and queues the walk, at most once per REISSUE_INTERVAL, and again when it stalls.
        void issueWalk(Step& argStep, RE::Actor& argActor, RE::Actor& argTarget);

        // Hands the item or note over; the step is done once the recipient holds it.
        void handOver(Step& argStep, RE::Actor& argActor, RE::Actor& argTarget);

        // Lets the step's offset go when it still owns one.
        static void releaseWalk(const Step& argStep);

        // The answer every call shares: the load, the token, the state and the reason of a failure.
        static nlohmann::json answer(const nlohmann::json& argParams, const Step& argStep);

        // Game thread only.
        std::unordered_map<std::string, Step> steps;
    };
}
