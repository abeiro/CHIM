// Direct-line offer and dialogue.action entry for one Papyrus plugin action.
// The registry in PluginActions keeps the single pending attempt. This class only remembers the
// line that advertised plugin_actions, and it refuses a message that is not that line.
// See docs/design/plugin-actions.md.

#pragma once

#include "core/LoadEpoch.h"
#include "features/dialogue/ActionReceipts.h"
#include "features/dialogue/DialoguePluginAction.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    // Offers the bounded dialogue list and starts one plugin_action on the existing registry.
    class PluginDialogue {
    public:
        // The one PluginDialogue of the plugin.
        static PluginDialogue& get();

        // Game thread. Stores this listener for a later plugin_action and returns the request array.
        // Empty when this load has no dialogue opt-in, so the caller leaves the field off the request.
        nlohmann::json offer(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection);

        // Game thread. A line that is not this offer drops it. An attempt already sent is cancelled
        // with argReason and is not reversed. The same chain leaves that attempt with its handler.
        void noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection, const char* argReason);

        // The line never left the plugin, so a later action must not use the offer.
        void withdrawOffer(const std::string& argChainId);

        // API worker. result.action is plugin_action. argReceipt is set only when the message asked for one.
        void onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload,
            std::optional<ActionReceipt> argReceipt);

        // A dropped link closes a dialogue attempt without posting and forgets the offer.
        void onDisconnected();

        // A load forgets the offer. The registry drops the attempt on its own ending path.
        void clear();

    private:
        struct Offer {
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            RE::FormID actorId = 0;
            std::uint32_t actorHandle = 0;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            std::optional<std::int64_t> acceptedMessageId;
            std::vector<DialoguePluginAction::OfferedRevision> offeredRevisions;
        };

        // Ids copied onto the game thread before any form is read again.
        struct Start {
            std::int64_t messageId = 0;
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            RE::FormID actorId = 0;
            std::uint32_t actorHandle = 0;
            std::int64_t characterId = 0;
            std::uint64_t connection = 0;
            std::string actionId;
            std::uint64_t revision = 0;
            std::string targetRid;
            float value = 0.0f;
            std::optional<ActionReceipt> receipt;
        };

        PluginDialogue() = default;

        // True when this message was already settled. A repeat does not post again.
        bool seenLocked(std::int64_t argMessageId) const;

        // Remembers argMessageId so a later copy of the same message is a replay.
        void rememberLocked(std::int64_t argMessageId);

        // Game thread. Rechecks the line, then asks the registry to send the handler event.
        void request(Start argStart);

        std::mutex mutex;
        std::string activeChain;
        std::optional<std::uint64_t> activeConnection;
        std::optional<Offer> capturedOffer;
        std::vector<std::int64_t> settledIds;
    };
}
