// Sends one multi-actor Director scene and admits the checked plan into DirectorScenePlayback.
// One-actor Director instructions and scene notes stay on their own routes. Each spoken line is
// requested on its own after the plan is admitted, and the next line is not requested until that
// line has been handed to the speaker.

#pragma once

#include "core/LoadEpoch.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // The scene route used when the player has selected a group and this connection advertises it.
    class DirectorSceneRequest {
    public:
        static constexpr auto REQUEST_PATH = "/api/v1/dialogue/director-scene";
        static constexpr auto LINE_PATH = "/api/v1/dialogue/director-scene/line";
        static constexpr auto REQUEST_TYPE = "dialogue.director.scene";
        static constexpr auto LINE_TYPE = "dialogue.director.scene.line";
        static constexpr auto PLAN_SCHEMA = "chim.director_scene.plan.v1";
        static constexpr std::size_t MAX_ACTORS = 6;
        static constexpr std::size_t MIN_ACTORS = 2;

        // Installs the playback callbacks. Call once after the playback worker has started.
        static void install();
        static void startMultichat();

        // Game thread. True when this connection's director_scene capability is current and the
        // player has explicitly selected at least two eligible group members.
        static bool eligible(const LoadSession& argSession);

        // Game thread. Queues the scene request for argText. False when nothing was queued.
        static bool send(const std::string& argText, const LoadSession& argSession);

        // One NPC of an automatic scene the server offered for a director moment, frozen on the game thread.
        struct MomentActor {
            RE::FormID    formId = 0;
            std::uint32_t nativeHandle = 0;
            std::string   rid;
            std::int64_t  characterId = 0;
        };

        // The microphone hold can stop a shared-queue scene before its addressee is transcribed.
        struct HeldCast {
            std::string conversationId;
            std::uint64_t connection = 0;
            std::vector<MomentActor> members;
        };
        static HeldCast captureSharedCast(const LoadSession& argSession);

        // Game thread. Queues the automatic scene the server offered as argMomentId (DirectorMoment) for exactly
        // argRoster, in the offered order: moment_id instead of text, and no action offers. One actor is allowed.
        // Refused, with a log line only, while another scene request is still being planned.
        static bool sendMoment(const std::string& argMomentId, const std::vector<MomentActor>& argRoster, const LoadSession& argSession,
            bool argAmbient = false);
        // Game thread. End idle scenes as soon as either member leaves earshot, even while planning.
        static void checkAmbient(const std::function<bool(const MomentActor&, const MomentActor&)>& argAudible);
        // Snapshot reservations and apply the latest ambient retirement to this load's start gate.
        static bool availableForPair(std::vector<RE::FormID>& argReserved, std::uint64_t argEpoch,
            std::chrono::steady_clock::time_point& argNextStart);
        // Only the exact chain that reserved this actor can present its voice.
        static bool reservedForScene(const std::string& argRid, const std::string& argExceptChain = {});
        // On a direct address, retire only the script that owns this exact actor. Return its original conversation ID.
        static std::string joinCast(const MomentActor& argMember, const LoadSession& argSession, std::vector<MomentActor>& argCast);

        // API worker. The fetched dialogue.director.scene payload for argMessageId.
        static void onPlan(std::int64_t argMessageId, std::uint64_t argOriginEpoch, const nlohmann::json& argPayload);

        // API worker. A queued dialogue.director.scene.line payload, when the line was not in the POST answer.
        static void onLine(std::int64_t argMessageId, std::uint64_t argOriginEpoch, const nlohmann::json& argPayload);

        // Any thread. Drops a scene request that has not been admitted and unblocks a line wait.
        static void cancel();

        // True when a second Director instruction should preserve the existing cast.
        static bool hasConcurrentScene();
        static void yieldSharedQueue();
        // Free the slot after the last completed turn.
        static void finish(const std::string& argChainId);
        // Retire only the failed scene on both peers.
        static void abort(const std::string& argChainId, bool argNotifyServer = true);

        // One actor frozen on the roster for follow_actor or inspect. followConnection is set for follow_actor.
        struct FrozenTarget {
            RE::FormID    formId = 0;
            std::uint32_t nativeHandle = 0;
            std::string   rid;
            std::string   name;
            bool          player = false;
            bool          dead = false;
            int           distance = 0;
            std::uint64_t followConnection = 0;
        };

        // Any thread. The roster row this scene captured for argAction and argTargetRid.
        // Inspect also requires argTargetName. Nothing once the scene is gone or the row was not sent.
        static std::optional<FrozenTarget> frozenTarget(const std::string& argChainId, RE::FormID argActorId, const std::string& argAction,
            const std::string& argTargetRid, const std::string& argTargetName);
    };
}
