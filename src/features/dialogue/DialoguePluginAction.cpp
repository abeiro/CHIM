// Dialogue plugin-action checks. See DialoguePluginAction.h.

#include "features/dialogue/DialoguePluginAction.h"



#include <algorithm>
#include <cmath>
#include <cstdint>

namespace chim {
    namespace {
        // True when argSegment is a lowercase id part: 1-31 characters, a letter first, then letters, digits or _.
        bool validSegment(std::string_view argSegment) {
            if (argSegment.empty() || argSegment.size() > 31 || argSegment[0] < 'a' || argSegment[0] > 'z') {
                return false;
            }
            return std::all_of(argSegment.begin(), argSegment.end(), [](char argCharacter) {
                return (argCharacter >= 'a' && argCharacter <= 'z') || (argCharacter >= '0' && argCharacter <= '9') || argCharacter == '_';
            });
        }

        // A form id written the way the plugin writes rids: eight uppercase hexadecimal digits.
        bool hexRid(std::string_view argText) {
            if (argText.size() != 8) {
                return false;
            }
            for (const unsigned char character : argText) {
                const bool digit = (character >= '0' && character <= '9') || (character >= 'A' && character <= 'F');
                if (!digit) {
                    return false;
                }
            }
            return true;
        }

        // The handler words, folded to lowercase. Anything else is reported as unknown.
        std::string lowerStatus(std::string_view argStatus) {
            std::string status(argStatus);
            for (char& character : status) {
                if (character >= 'A' && character <= 'Z') {
                    character = static_cast<char>(character - 'A' + 'a');
                }
            }
            return status;
        }
    }

    bool DialoguePluginAction::capabilityOn(const nlohmann::json& argCapabilities) {
        // A missing field, a number, or a string leaves the offer off.
        if (!argCapabilities.is_object()) {
            return false;
        }
        const auto found = argCapabilities.find(CAPABILITY);
        return found != argCapabilities.end() && found->is_boolean() && found->get<bool>();
    }

    std::string DialoguePluginAction::canonicalId(std::string_view argActionId) {
        // Papyrus may hand the id back in another case. Two colons, or the reserved namespace, are refused.
        std::string id(argActionId);
        for (char& character : id) {
            if (character >= 'A' && character <= 'Z') {
                character = static_cast<char>(character - 'A' + 'a');
            }
        }
        const auto colon = id.find(':');
        if (colon == std::string::npos || id.find(':', colon + 1) != std::string::npos) {
            return {};
        }
        const auto name = std::string_view(id).substr(0, colon);
        const auto action = std::string_view(id).substr(colon + 1);
        if (name == "chim" || !validSegment(name) || !validSegment(action)) {
            return {};
        }
        return id;
    }

    bool DialoguePluginAction::dialogueItemAllowed(std::int32_t argItem) {
        // Optional and forbidden are declarations. Required would name an item the dialogue payload does not carry.
        return argItem == 0 || argItem == 2;
    }

    std::uint64_t DialoguePluginAction::takeRevision(std::uint64_t& argNext) {
        // The same load can update a declaration without moving the load epoch, so the epoch alone cannot
        // tell an offer from the declaration that replaced it.
        const auto issued = argNext == 0 ? 1 : argNext;
        if (argNext != UINT64_MAX) {
            argNext = issued + 1;
        }
        return issued;
    }

    nlohmann::json DialoguePluginAction::offerList(const std::vector<ListedAction>& argActions) {
        // Dialogue offers a living caster or player and sends one fixed whole-number value.
        auto list = nlohmann::json::array();
        for (const auto& action : argActions) {
            if (!action.dialogue || !dialogueItemAllowed(action.item) || !action.livingActorTarget ||
                !action.wholeNumber || !(action.minValue <= 0 && action.maxValue >= 0)) {
                continue;
            }
            list.push_back({{"id", action.id}, {"description", action.description}, {"targets", {"caster", "player"}},
                {"min", 0}, {"max", 0}, {"whole", true}, {"rev", action.revision}});
            if (list.size() == MAX_OFFERED) {
                break;
            }
        }
        return list;
    }

    std::optional<DialoguePluginAction::ParsedAction> DialoguePluginAction::parse(const nlohmann::json& argObject) {
        // The server echo has these four keys and no others. A model-chosen amount is still checked later
        // against the declaration; this only accepts the shape.
        if (!argObject.is_object() || argObject.size() != 4 || !argObject.contains("id") || !argObject.contains("rev") ||
            !argObject.contains("target_rid") || !argObject.contains("value")) {
            return std::nullopt;
        }
        if (!argObject["id"].is_string() || !argObject["rev"].is_number_unsigned() || !argObject["target_rid"].is_string() ||
            !argObject["value"].is_number()) {
            return std::nullopt;
        }
        const auto id = canonicalId(argObject["id"].get<std::string>());
        const auto targetRid = argObject["target_rid"].get<std::string>();
        const auto value = argObject["value"].get<double>();
        if (id.empty() || !hexRid(targetRid) || !std::isfinite(value)) {
            return std::nullopt;
        }
        ParsedAction parsed;
        parsed.id = id;
        parsed.revision = argObject["rev"].get<std::uint64_t>();
        parsed.targetRid = targetRid;
        parsed.value = value;
        return parsed;
    }

    bool DialoguePluginAction::valueFits(float argMin, float argMax, bool argWholeNumber, double argValue) {
        // The bounds are the declaration's. A fixed zero is just the value that fits a zero-to-zero declaration.
        if (!std::isfinite(argValue) || argValue < static_cast<double>(argMin) || argValue > static_cast<double>(argMax)) {
            return false;
        }
        return !argWholeNumber || std::floor(argValue) == argValue;
    }

    DialoguePluginAction::Decision DialoguePluginAction::route(const CapturedLine& argLine, const IncomingAction& argIncoming,
        const Registration& argRegistration, bool argBusy) {
        // The line, the load and the registration are checked before a handler event is sent.
        Decision refused;
        refused.kind = Decision::Kind::Report;
        refused.outcome = "refused";
        refused.reason = "binding_mismatch";
        if (!argIncoming.parsed) {
            return refused;
        }
        // A message from a load that is not being played is not posted. A missing offer on the current
        // load is a cancellation, handled below.
        if (!argIncoming.loadReady || argIncoming.epoch == 0 ||
            (argLine.present && (argLine.epoch != argIncoming.epoch || argLine.sessionId != argIncoming.sessionId))) {
            Decision dropped;
            dropped.kind = Decision::Kind::Discard;
            return dropped;
        }
        if (argLine.present && argLine.acceptedMessageId && *argLine.acceptedMessageId == argIncoming.messageId) {
            Decision replay;
            replay.kind = Decision::Kind::Replay;
            return replay;
        }
        const bool sameLine = argLine.present && argIncoming.connectionLive && argLine.connection == argIncoming.connection &&
            argLine.chainId == argIncoming.chainId && argLine.ownerRid == argIncoming.ownerRid && argLine.characterId == argIncoming.characterId &&
            argLine.sessionId == argIncoming.sessionId;
        if (!sameLine) {
            Decision cancelled;
            cancelled.kind = Decision::Kind::Report;
            cancelled.outcome = "cancelled";
            cancelled.reason = "superseded";
            return cancelled;
        }
        if (argLine.acceptedMessageId) {
            return refused;
        }
        if (argBusy) {
            Decision busy;
            busy.kind = Decision::Kind::Report;
            busy.outcome = "refused";
            busy.reason = "busy";
            return busy;
        }
        if (!argRegistration.found || !argRegistration.dialogue || argRegistration.revision != argIncoming.action.revision) {
            Decision changed;
            changed.kind = Decision::Kind::Report;
            changed.outcome = "refused";
            changed.reason = "registration_changed";
            return changed;
        }
        constexpr std::string_view playerRid = "00000014";
        if (argIncoming.action.targetRid != argLine.ownerRid && argIncoming.action.targetRid != playerRid) {
            return refused;
        }
        const OfferedRevision offered{argIncoming.action.id, argIncoming.action.revision};
        if (std::find(argLine.offeredRevisions.begin(), argLine.offeredRevisions.end(), offered) == argLine.offeredRevisions.end()
            || argIncoming.action.value != 0 || !dialogueItemAllowed(argRegistration.item)) {
            return refused;
        }
        if (!valueFits(argRegistration.minValue, argRegistration.maxValue, argRegistration.wholeNumber, argIncoming.action.value)) {
            return refused;
        }
        Decision ready;
        ready.kind = Decision::Kind::Dispatch;
        return ready;
    }

    DialoguePluginAction::ReceiptWords DialoguePluginAction::pluginReport(std::string_view argStatus) {
        // The handler's own word is not a witnessed change in the actor.
        const auto status = lowerStatus(argStatus);
        if (status == "succeeded") {
            return {"unknown", "plugin_succeeded"};
        }
        if (status == "failed") {
            return {"failed", "plugin_failed"};
        }
        if (status == "skipped") {
            return {"refused", "plugin_skipped"};
        }
        return {"unknown", "plugin_unknown"};
    }

    DialoguePluginAction::ReceiptWords DialoguePluginAction::handlerTimeout() {
        // The event was already sent. Timing out does not undo whatever the handler did.
        return {"expired", "handler_timeout"};
    }

    DialoguePluginAction::ReceiptWords DialoguePluginAction::handlerUnavailable() {
        // The event was not sent.
        return {"failed", "handler_unavailable"};
    }

    DialoguePluginAction::ReceiptWords DialoguePluginAction::registrationChanged() {
        // The owner or the revision moved between the offer and the send.
        return {"refused", "registration_changed"};
    }
}
