// Offline checks for the dialogue plugin-action offer, the action object and the receipt words.
// This program does not link the game or chim.dll.

#include "features/dialogue/DialoguePluginAction.h"

#include <iostream>
#include <string>
#include <string_view>

namespace {
    int failures = 0;

    // Records one failed check. A passing check is silent.
    void expect(bool argPassed, const char* argName) {
        if (!argPassed) {
            std::cerr << "FAIL " << argName << '\n';
            ++failures;
        }
    }

    chim::DialoguePluginAction::ListedAction healRow(std::uint64_t argRevision, bool argDialogue) {
        chim::DialoguePluginAction::ListedAction row;
        row.id = "sample:heal";
        row.description = "Heal the target by nothing. The value is fixed at zero and no item is used.";
        row.livingActorTarget = true;
        row.item = 2;
        row.minValue = 0.0f;
        row.maxValue = 0.0f;
        row.wholeNumber = true;
        row.dialogue = argDialogue;
        row.revision = argRevision;
        return row;
    }

    chim::DialoguePluginAction::CapturedLine lineFor() {
        chim::DialoguePluginAction::CapturedLine line;
        line.present = true;
        line.epoch = 4;
        line.sessionId = "session-a";
        line.chainId = "chain-a";
        line.connection = 7;
        line.ownerRid = "0001A694";
        line.characterId = 42;
        line.offeredRevisions.emplace_back("sample:heal", 2);
        return line;
    }

    chim::DialoguePluginAction::IncomingAction actionFor(const nlohmann::json& argObject) {
        chim::DialoguePluginAction::IncomingAction incoming;
        incoming.messageId = 11;
        incoming.epoch = 4;
        incoming.sessionId = "session-a";
        incoming.chainId = "chain-a";
        incoming.ownerRid = "0001A694";
        incoming.characterId = 42;
        incoming.loadReady = true;
        incoming.connectionLive = true;
        incoming.connection = 7;
        if (const auto parsed = chim::DialoguePluginAction::parse(argObject)) {
            incoming.parsed = true;
            incoming.action = *parsed;
        }
        return incoming;
    }

    nlohmann::json healObject(std::uint64_t argRevision, const char* argTarget, double argValue) {
        return {{"id", "sample:heal"}, {"rev", argRevision}, {"target_rid", argTarget}, {"value", argValue}};
    }

    chim::DialoguePluginAction::Registration registrationFor(std::uint64_t argRevision) {
        chim::DialoguePluginAction::Registration registration;
        registration.found = true;
        registration.dialogue = true;
        registration.revision = argRevision;
        registration.item = 2;
        registration.minValue = 0.0f;
        registration.maxValue = 0.0f;
        registration.wholeNumber = true;
        return registration;
    }
}

int main() {
    using chim::DialoguePluginAction;
    const auto caps = nlohmann::json{{"dialogue_plugin_actions", true}, {"sheathe_weapon", true}};
    expect(DialoguePluginAction::capabilityOn(caps), "capability true");
    expect(!DialoguePluginAction::capabilityOn(nlohmann::json::object()), "old server omits the capability");
    expect(!DialoguePluginAction::capabilityOn({{"dialogue_plugin_actions", 1}}), "integer capability stays off");
    expect(!DialoguePluginAction::capabilityOn({{"dialogue_plugin_actions", false}}), "false capability stays off");
    expect(DialoguePluginAction::canonicalId("Sample:Heal") == "sample:heal", "id is canonical");
    expect(DialoguePluginAction::canonicalId("chim:heal").empty(), "chim namespace is reserved");
    expect(!DialoguePluginAction::dialogueItemAllowed(1), "dialogue cannot require an item");
    expect(DialoguePluginAction::dialogueItemAllowed(2), "forbidden item is allowed");

    std::uint64_t next = 1;
    const auto first = DialoguePluginAction::takeRevision(next);
    const auto second = DialoguePluginAction::takeRevision(next);
    expect(first == 1 && second == 2 && second > first && next == 3, "revision only moves forward");

    std::vector<DialoguePluginAction::ListedAction> rows;
    rows.push_back(healRow(2, false));
    rows.push_back(healRow(2, true));
    auto required = healRow(3, true);
    required.item = 1;
    required.id = "sample:needs_item";
    rows.push_back(required);
    for (int index = 0; index < 20; ++index) {
        auto extra = healRow(static_cast<std::uint64_t>(index + 4), true);
        extra.id = "sample:extra_" + std::to_string(index);
        rows.push_back(extra);
    }
    const auto offered = DialoguePluginAction::offerList(rows);
    expect(offered.is_array() && offered.size() == 16, "at most 16 dialogue rows");
    expect(offered[0]["id"] == "sample:heal" && offered[0]["rev"] == 2 && offered[0]["targets"] == nlohmann::json::array({"caster", "player"}) && offered[0]["whole"] == true &&
            offered[0]["min"] == 0.0 && offered[0]["max"] == 0.0 && offered[0].contains("description"),
        "heal row shape");
    expect(!offered[0].contains("item") && !offered[0].contains("owner"), "offer leaves owner and item off the row");
    expect(DialoguePluginAction::offerList({healRow(1, false)}).empty(), "player-only registration is not advertised");

    const auto parsed = DialoguePluginAction::parse(healObject(2, "00000014", 0));
    expect(parsed && parsed->id == "sample:heal" && parsed->revision == 2 && parsed->targetRid == "00000014" && parsed->value == 0.0, "fixed zero parses");
    auto extra = healObject(2, "00000014", 0);
    extra["item"] = "none";
    expect(!DialoguePluginAction::parse(extra), "an extra key is refused");
    expect(!DialoguePluginAction::parse(healObject(2, "14", 0)), "a short rid is refused");
    expect(!DialoguePluginAction::parse({{"id", "sample:heal"}, {"rev", -1}, {"target_rid", "00000014"}, {"value", 0}}), "a negative revision is refused");

    const auto line = lineFor();
    const auto ready = DialoguePluginAction::route(line, actionFor(healObject(2, "00000014", 0)), registrationFor(2), false);
    expect(ready.kind == DialoguePluginAction::Decision::Kind::Dispatch, "matching heal is dispatched");
    const auto unoffered = DialoguePluginAction::route(line, actionFor(healObject(3, "00000014", 0)), registrationFor(3), false);
    expect(unoffered.kind == DialoguePluginAction::Decision::Kind::Report && std::string_view(unoffered.reason) == "binding_mismatch",
        "a current registration that the line never offered is refused");
    const auto otherActor = DialoguePluginAction::route(line, actionFor(healObject(2, "0001A695", 0)), registrationFor(2), false);
    expect(otherActor.kind == DialoguePluginAction::Decision::Kind::Report && std::string_view(otherActor.reason) == "binding_mismatch",
        "a third actor is not an offered target");
    const auto caster = DialoguePluginAction::route(line, actionFor(healObject(2, "0001A694", 0)), registrationFor(2), false);
    expect(caster.kind == DialoguePluginAction::Decision::Kind::Dispatch, "the exact caster is an offered target");
    const auto staleRevision = DialoguePluginAction::route(line, actionFor(healObject(1, "00000014", 0)), registrationFor(2), false);
    expect(staleRevision.kind == DialoguePluginAction::Decision::Kind::Report && std::string_view(staleRevision.reason) == "registration_changed",
        "an old revision is refused");
    const auto busy = DialoguePluginAction::route(line, actionFor(healObject(2, "00000014", 0)), registrationFor(2), true);
    expect(busy.kind == DialoguePluginAction::Decision::Kind::Report && std::string_view(busy.reason) == "busy", "an open attempt blocks the line");
    auto otherChain = actionFor(healObject(2, "00000014", 0));
    otherChain.chainId = "chain-b";
    const auto superseded = DialoguePluginAction::route(line, otherChain, registrationFor(2), false);
    expect(superseded.kind == DialoguePluginAction::Decision::Kind::Report && std::string_view(superseded.outcome) == "cancelled" &&
            std::string_view(superseded.reason) == "superseded",
        "a new line cancels before dispatch");
    auto accepted = line;
    accepted.acceptedMessageId = 11;
    const auto replay = DialoguePluginAction::route(accepted, actionFor(healObject(2, "00000014", 0)), registrationFor(2), false);
    expect(replay.kind == DialoguePluginAction::Decision::Kind::Replay, "the same message is not posted twice");
    auto loaded = actionFor(healObject(2, "00000014", 0));
    loaded.epoch = 5;
    loaded.sessionId = "session-b";
    loaded.loadReady = false;
    const auto dropped = DialoguePluginAction::route(line, loaded, registrationFor(2), false);
    expect(dropped.kind == DialoguePluginAction::Decision::Kind::Discard, "another load posts nothing");
    const auto amount = DialoguePluginAction::route(line, actionFor(healObject(2, "00000014", 1)), registrationFor(2), false);
    expect(amount.kind == DialoguePluginAction::Decision::Kind::Report && std::string_view(amount.reason) == "binding_mismatch",
        "a value outside the fixed zero is refused");
    auto playerOnly = registrationFor(2);
    playerOnly.dialogue = false;
    expect(DialoguePluginAction::route(line, actionFor(healObject(2, "00000014", 0)), playerOnly, false).reason == std::string_view("registration_changed"),
        "a player-only registration is not started from dialogue");

    const auto succeeded = DialoguePluginAction::pluginReport("Succeeded");
    expect(std::string_view(succeeded.outcome) == "unknown" && std::string_view(succeeded.reason) == "plugin_succeeded", "success is not observed");
    expect(std::string_view(succeeded.outcome) != "applied", "success is never applied");
    expect(std::string_view(DialoguePluginAction::pluginReport("failed").reason) == "plugin_failed", "failed maps");
    expect(std::string_view(DialoguePluginAction::pluginReport("skipped").outcome) == "refused", "skipped is refused");
    expect(std::string_view(DialoguePluginAction::pluginReport("later").reason) == "plugin_unknown", "a later word is unknown");
    expect(std::string_view(DialoguePluginAction::handlerTimeout().outcome) == "expired" &&
            std::string_view(DialoguePluginAction::handlerTimeout().reason) == "handler_timeout",
        "timeout does not claim a reversal");
    expect(std::string_view(DialoguePluginAction::handlerUnavailable().reason) == "handler_unavailable", "a missing handler is failed");

    if (failures != 0) {
        std::cerr << failures << " failed\n";
        return 1;
    }
    std::cout << "plugin dialogue checks passed\n";
    return 0;
}
