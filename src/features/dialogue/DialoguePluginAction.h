// Plain dialogue-plugin action checks shared by the registry and the offline fixture.
// No game objects are read here. The registry still owns the one pending attempt.
// See docs/design/plugin-actions.md.

#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace chim {
    // Wire shape and registration rules for a Papyrus action a direct line may offer.
    class DialoguePluginAction {
    public:
        // Health capability. Only the JSON boolean true turns the offer on.
        static constexpr auto CAPABILITY = "dialogue_plugin_actions";
        // dialogue.request array. Omitted when this line has nothing to offer.
        static constexpr auto REQUEST_FIELD = "plugin_actions";
        // dialogue.action name, and the object carried beside it.
        static constexpr auto ACTION = "plugin_action";
        static constexpr auto RESULT_FIELD = "plugin_action";
        static constexpr std::size_t MAX_OFFERED = 16;

        // One stored declaration, copied without a form pointer.
        struct ListedAction {
            std::string id;
            std::string description;
            bool livingActorTarget = false;
            std::int32_t item = 0;
            float minValue = 0.0f;
            float maxValue = 0.0f;
            bool wholeNumber = false;
            bool dialogue = false;
            std::uint64_t revision = 0;
        };

        // The registration the route compares with the chosen revision.
        struct Registration {
            bool found = false;
            bool dialogue = false;
            std::uint64_t revision = 0;
            std::int32_t item = 0;
            float minValue = 0.0f;
            float maxValue = 0.0f;
            bool wholeNumber = false;
        };

        // result.plugin_action when the four keys are present and usable.
        struct ParsedAction {
            std::string id;
            std::uint64_t revision = 0;
            std::string targetRid;
            double value = 0.0;
        };

        using OfferedRevision = std::pair<std::string, std::uint64_t>;

        // The direct line that advertised the list.
        struct CapturedLine {
            bool present = false;
            std::uint64_t epoch = 0;
            std::string sessionId;
            std::string chainId;
            std::uint64_t connection = 0;
            std::string ownerRid;
            std::int64_t characterId = 0;
            std::optional<std::int64_t> acceptedMessageId;
            std::vector<OfferedRevision> offeredRevisions;
        };

        // The dialogue.action fields the route can see before it touches the game.
        struct IncomingAction {
            std::int64_t messageId = 0;
            std::uint64_t epoch = 0;
            std::string sessionId;
            std::string chainId;
            std::string ownerRid;
            std::int64_t characterId = 0;
            bool loadReady = false;
            bool connectionLive = false;
            std::uint64_t connection = 0;
            bool parsed = false;
            ParsedAction action;
        };

        // What the caller should do with this message. Report is one receipt. Replay and Discard post nothing.
        struct Decision {
            enum class Kind : std::uint8_t { Dispatch, Replay, Discard, Report };

            Kind kind = Kind::Report;
            const char* outcome = nullptr;
            const char* reason = nullptr;
        };

        // Outcome and reason for one receipt. plugin_succeeded is never "applied".
        struct ReceiptWords {
            const char* outcome = "unknown";
            const char* reason = "plugin_unknown";
        };

        // True only when server.capabilities.dialogue_plugin_actions is the JSON boolean true.
        static bool capabilityOn(const nlohmann::json& argCapabilities);

        // Lowercase namespace:action, or empty when the id is not usable. The namespace chim is reserved.
        static std::string canonicalId(std::string_view argActionId);

        // Dialogue cannot require an inventory item. The player registration still can.
        static bool dialogueItemAllowed(std::int32_t argItem);

        // Next revision for this process. The counter only moves forward. Zero is not issued.
        static std::uint64_t takeRevision(std::uint64_t& argNext);

        // At most MAX_OFFERED dialogue rows, in the order given. An empty array is left off the request.
        static nlohmann::json offerList(const std::vector<ListedAction>& argActions);

        // Exactly id, rev, target_rid and value. Any other shape is refused.
        static std::optional<ParsedAction> parse(const nlohmann::json& argObject);

        // True when argValue sits inside the declared bounds, and is a whole number when required.
        static bool valueFits(float argMin, float argMax, bool argWholeNumber, double argValue);

        // Pre-dispatch choice from the captured line, the message and the registration copied now.
        // argBusy is the one open attempt, player or dialogue.
        static Decision route(const CapturedLine& argLine, const IncomingAction& argIncoming, const Registration& argRegistration, bool argBusy);

        // A handler word mapped onto a receipt. Succeeded stays unknown because the game was not read.
        static ReceiptWords pluginReport(std::string_view argStatus);

        // The registry closed the attempt after the event was sent, or could not send it.
        static ReceiptWords handlerTimeout();
        static ReceiptWords handlerUnavailable();
        static ReceiptWords registrationChanged();
    };
}
