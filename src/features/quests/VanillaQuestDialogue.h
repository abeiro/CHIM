// Vanilla and modded quest progression from CHIM dialogue. It is switched on and off only in the
// server's settings (quest.vanilla.enabled, on by default; quest.vanilla.shadow, on by default), which
// the plugin mirrors: it reads both at connect and at every load, flips to off when a decision answer
// says off, and while it holds off (or nothing yet) a played reply reads them again, at most once a
// minute. A value not read yet counts as off (enabled) and on (shadow), so nothing is listed or sent
// until the first read answers. After an NPC's reply to the player has
// played, the quest lines the game would offer that NPC are sent to the server, which reads the
// exchange from its own records and picks the line it meant, if any. In shadow mode (the default) the
// answer is only logged; otherwise the chosen line runs, but only while its quest is still at the
// stage it was listed at, the NPC is still near, the same game is loaded and no newer player line,
// cancel or cell change came first.

#pragma once

#include "net/ApiClient.h"
#include "skyrim/QuestDialogue.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    class VanillaQuestDialogue {
    public:
        static constexpr auto DECIDE_PATH = "/api/v1/quests/vanilla-decide";
        static constexpr auto ENABLED_KEY = "quest.vanilla.enabled";
        static constexpr auto SHADOW_KEY = "quest.vanilla.shadow";

        static VanillaQuestDialogue& get();

        // True when the server's quest.vanilla.enabled was read as on.
        static bool enabled();

        // Any thread: reads both server switches again (GET /api/v1/edit/config/{key}); argReason is logged.
        void refreshSettings(const char* argReason);


        // Speaker thread: an ordinary NPC reply to the player was reported played. Lists the NPC's
        // offered quest lines on the game thread and asks the server, after the played report.
        void onReplyPlayed(std::int64_t argMessageId, RE::FormID argSpeakerId, std::uint64_t argOriginEpoch, const std::string& argSessionId);

        // Any thread: a new player line, a cancel or a player cell change; any decision in flight is dropped.
        void invalidate(const char* argReason);

        // Any thread: a dialogue line ended; its linked topics are offered next.
        void onTopicInfoEnded(RE::FormID argSpeakerId, RE::FormID argInfoId);

        // Any thread: a quest stage was set; confirms a run that was waiting for it.
        void onQuestStage(RE::FormID argQuestId, std::uint16_t argStage);

    private:
        // What was sent for one reply, kept to check the server's answer against it.
        struct SentOption {
            RE::FormID  infoId = 0;
            RE::FormID  questId = 0;
            std::string normalizedPrompt;
        };
        struct Sent {
            std::int64_t            messageId = 0;
            RE::FormID              speakerId = 0;
            std::uint64_t           originEpoch = 0;
            std::string             sessionId;
            std::uint64_t           generation = 0;
            std::vector<SentOption> options;
        };
        // A run waiting for a stage event of its quest, or of a quest its fragment sets.
        struct Pending {
            std::vector<std::pair<RE::FormID, std::uint16_t>> stagesBefore;
            std::string                                       actionId;
        };

        // Game thread: lists the options and posts the decision request.
        void sendDecision(std::int64_t argMessageId, RE::FormID argSpeakerId, std::uint64_t argOriginEpoch, const std::string& argSessionId,
            std::uint64_t argGeneration);

        // Worker thread: logs the server's answer and queues a run when it says so.
        void onAnswer(const Sent& argSent, int argStatus, const nlohmann::json& argBody);

        // Game thread: checks every guard again and runs the chosen line.
        void apply(const Sent& argSent, const nlohmann::json& argRun);

        // Game thread: logs whether the quest moved, after the run finished or timed out.
        void confirm(const std::string& argActionId, std::uint64_t argEpoch);

        // The request body of one option, or null when a form cannot be named for the server.
        static std::optional<nlohmann::json> optionJson(const QuestDialogue::Option& argOption);

        // One mirrored server switch: 1 on, 0 off, -1 not read.
        struct Mirror {
            std::atomic<int> state{-1};
        };

        // Worker thread: stores one GET answer for a switch; anything unusable makes it unknown.
        void storeSetting(bool argShadow, const ApiResponse& argResponse, const char* argReason);

        Mirror enabledMirror;
        Mirror shadowMirror;
        // Steady-clock milliseconds of the last re-read a played reply asked for while the switch was not on.
        std::atomic<std::int64_t> lastReplyRefresh{0};
        // The topic index is built the first time it is needed, on the game thread.
        bool indexBuilt = false;
        // Bumped by every invalidation; a decision made under another generation never runs.
        std::atomic<std::uint64_t> generation{0};
        // Runs waiting for confirmation and action IDs already run in this game; guarded by stateMutex.
        std::mutex              stateMutex;
        std::optional<Pending>  pending;
        std::deque<std::string> appliedActions;
    };
}
