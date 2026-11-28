// Toast: a direct line may offer toast when the managed listener is loaded and not seated.
// dialogue.action then plays the donor ScriptProxy idles on that exact actor: 0x0010528A, then
// 0x00103656. The second idle is requested only while this action still owns the gap. PlayIdle's
// answer is recorded as a dispatch. It is not treated as the animation finishing. Nothing is saved,
// and this slice does not post an action receipt. See docs/design/dialogue-actions.md.

#pragma once

#include "core/LoadEpoch.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

namespace chim {
    // Offers the direct-line flag and requests the two toast idles for the captured actor.
    class Toast {
    public:
        // Health capability and the integer flag on a direct player line.
        static constexpr auto CAPABILITY = "toast";
        // dialogue.action name and the result field. The field is JSON true; the request flag is integer 1.
        static constexpr auto ACTION = "toast";
        static constexpr auto RESULT_FIELD = "toast";
        // HerikaServer 015c076e ScriptProxy PlayIdle pair. The second idle releases the first pose.
        static constexpr RE::FormID START_IDLE = 0x0010528A;
        static constexpr RE::FormID RELEASE_IDLE = 0x00103656;
        // Longest gap between the two requests. Matches the speech estimate ceiling so a line cannot
        // leave the first pose in place forever. Reaching it is not animation completion.
        static constexpr auto MAX_RELEASE_WAIT = std::chrono::seconds(45);

        // The one Toast of the plugin.
        static Toast& get();

        // Game thread: true when argActor may be offered the flag on this direct line. Records the actor,
        // chain, load and capability generation a later action has to match. A seated actor is refused.
        bool offer(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection);

        // Game thread. The same eligibility as offer(), without replacing the direct-line offer.
        bool sceneEligible(RE::Actor& argActor, const LoadSession& argSession);

        // Game thread. Starts the toast idles for a scene line. The direct-line offer is left as it is.
        bool runScene(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection,
            std::int64_t argMessageId);

        // Game thread: a direct line moved on. Drops a captured offer that is not this line, and marks a
        // toast from another chain so its second idle is not requested as a finished toast.
        void noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection);

        // Any thread: the direct line was not queued, so its offer must not accept an action.
        void withdrawOffer(const std::string& argChainId);

        // API worker: a dialogue.action whose result.action is toast and whose result field is JSON true.
        // A receipt on the message is not posted.
        void onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload);

        // Game thread: the actor died or entered bleedout. The helper must not request another idle for them.
        void onActorLost(RE::FormID argActorId);

        // Any thread: a load or a new game drops the offer and a toast that has not finished its requests.
        void clear();

        // Game thread. The helper may keep waiting only for this token, handle, load, chain and start idle.
        bool isCurrent(RE::Actor* actor, const std::string& token);

        // Game thread. True once the speaking window has left this actor, or the gap has reached its cap.
        // Two quiet reads are required so a short pause between sentences is not the end of the line.
        bool mayRelease(RE::Actor* actor, const std::string& token);

        // Game thread. True when a cancelled toast may still request the release idle on this standing actor.
        // A seated, dead or unloaded actor does not get that request.
        bool stopOwned(RE::Actor* actor, const std::string& token);

        // Game thread. Records the idle just passed to PlayIdle. accepted is that call's return value.
        // Neither value means the idle finished or even started on screen.
        bool noteIdle(RE::Actor* actor, const std::string& token, RE::FormID idleId, bool accepted);

        // Game thread. The helper finished requesting idles, or stopped between them.
        void onResult(RE::Actor* actor, const std::string& token, const std::string& reason);

    private:
        enum class Block : std::uint8_t { Unavailable, Ineligible, Seated };

        struct Gate {
            std::int64_t characterId = 0;
            std::uint32_t nativeHandle = 0;
        };

        struct Offer {
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            RE::FormID actorId = 0;
            std::uint32_t nativeHandle = 0;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            std::optional<std::int64_t> acceptedMessageId;
        };

        struct Pose {
            std::int64_t messageId = 0;
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            RE::FormID actorId = 0;
            std::uint32_t nativeHandle = 0;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            std::string token;
            bool helper = false;
            std::string stopReason;
            RE::FormID currentIdle = 0;
            std::chrono::steady_clock::time_point notedAt{};
            std::uint8_t quietPolls = 0;
        };

        Toast() = default;

        // Game thread. nullopt is Unavailable when the actor cannot be used, Seated when they are in a
        // seat, and Ineligible when they are loaded but not alive. argCharacterId 0 accepts the registered character.
        std::optional<Gate> gate(RE::Actor& argActor, const LoadSession& argSession, std::int64_t argCharacterId, Block& argBlock);

        // Queues the recheck and the helper. Does not call PlayIdle on this thread.
        void schedule(Pose argPose);

        // Game thread: rechecks the actor, then asks the helper to request the two idles.
        void start(const Pose& argPose);

        std::mutex mutex;
        std::string activeChain;
        std::optional<std::uint64_t> activeConnection;
        std::optional<Offer> capturedOffer;
        std::unordered_map<RE::FormID, Pose> poses;
    };
}
