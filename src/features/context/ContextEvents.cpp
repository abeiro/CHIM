// Context events. See ContextEvents.h.

#include "features/context/ContextEvents.h"

#include "core/Config.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "features/npcs/NpcRegistration.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"

#include <chrono>
#include <string>
#include <vector>

namespace chim {
    void ContextEvents::onPlayerLocationChanged(RE::BGSLocation* argLocation) {
        // Leaving every named location (open wilderness) gives no new location, so nothing is sent.
        const auto name = argLocation ? Text::from(argLocation->GetFullName()) : std::string();
        if (name.empty()) {
            return;
        }
        nlohmann::json payload = {{"name", name}, {"location_rid", ReferenceResolver::toRid(argLocation->GetFormID())}};
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (const auto* cell = player ? player->GetParentCell() : nullptr) {
            payload["cell_rid"] = ReferenceResolver::toRid(cell->GetFormID());
            payload["interior"] = cell->IsInteriorCell();
        }
        send("location", {{player, "actor"}}, std::move(payload));
    }

    void ContextEvents::onTopicInfo(bool argEnded) {
        // MenuTopicManager only has a topic and a speaker while the dialogue menu is talking; any
        // other line (greetings, scenes, combat barks) is read from the subtitles. A line that just
        // began may get its subtitle a frame later, so the subtitles are checked again then.
        const auto* menu = RE::MenuTopicManager::GetSingleton();
        const auto  menuSpeaker = menu ? menu->speaker.get() : nullptr;
        if (menu && menu->currentTopicInfo && menuSpeaker) {
            captureMenuDialogue(menu, menuSpeaker->As<RE::Actor>(), argEnded);
            return;
        }
        scanSubtitles();
        const auto* tasks = SKSE::GetTaskInterface();
        if (!argEnded && tasks) {
            tasks->AddTask([]() { scanSubtitles(); });
        }
    }

    void ContextEvents::onDialogueMenuOpened() {
        // A new conversation: every line until the menu closes shares this chain_id, and the same
        // topic chosen again in a later conversation is reported again.
        menuChainId = Uuid::random();
        lastMenuPlayerLine.clear();
        lastMenuReply.clear();
    }

    void ContextEvents::captureMenuDialogue(const RE::MenuTopicManager* argMenu, RE::Actor* argNpc, bool argEnded) {
        // The selected node holds the player's line (topicText) and the NPC's reply (responses). The
        // reply is complete only when the topic ends. Reply lines are also marked as on screen, so
        // their subtitles are not reported a second time as ambient dialogue.
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* node = argMenu->selectedResponseNode;
        // Falls back to the last selected dialogue when no node is selected, as the old plugin did.
        auto* dialogue = node && node->item ? node->item : argMenu->lastSelectedDialogue;
        if (!argNpc || !player || !dialogue || !SaveState::isTimelineReady()) {
            return;
        }
        NpcRegistration::onActorLoaded(argNpc);
        if (menuChainId.empty()) {
            menuChainId = Uuid::random();
        }

        // Topic details shared by both sides of the exchange: the chosen topic text, the topic and
        // the quest that owns it.
        const auto     playerLine = Text::from(dialogue->topicText.c_str());
        nlohmann::json details = nlohmann::json::object();
        if (!playerLine.empty()) {
            details["topic"] = Text::limit(playerLine, MAX_TEXT_LENGTH);
        }
        if (const auto* topic = argMenu->currentTopicInfo ? argMenu->currentTopicInfo->parentTopic : nullptr) {
            details["topic_rid"] = ReferenceResolver::toRid(topic->GetFormID());
            if (topic->ownerQuest) {
                details["quest_rid"] = ReferenceResolver::toRid(topic->ownerQuest->GetFormID());
            }
        }

        if (!playerLine.empty() && playerLine != lastMenuPlayerLine) {
            lastMenuPlayerLine = playerLine;
            auto payload = details;
            payload["text"] = Text::limit(playerLine, MAX_TEXT_LENGTH);
            send("menu_dialogue", {{player, "speaker"}, {argNpc, "listener"}}, std::move(payload), menuChainId);
        }
        if (!argEnded) {
            return;
        }

        std::string reply;
        const auto  npcRid = ReferenceResolver::toRid(argNpc->GetFormID());
        for (const auto* response : dialogue->responses) {
            const auto part = response ? Text::from(response->text.c_str()) : std::string();
            if (!part.empty()) {
                reply += reply.empty() ? part : " " + part;
                subtitlesOnScreen.insert(npcRid + "|" + part);
            }
        }
        if (!reply.empty() && reply != lastMenuReply) {
            lastMenuReply = reply;
            auto payload = details;
            payload["text"] = Text::limit(reply, MAX_TEXT_LENGTH);
            send("menu_dialogue", {{argNpc, "speaker"}, {player, "listener"}}, std::move(payload), menuChainId);
        }
    }

    void ContextEvents::scanSubtitles() {
        // The subtitle list is copied under the game's own lock, then read without it. The speaker
        // handle is resolved afterwards, which keeps the actor alive while it is read.
        if (!SaveState::isTimelineReady()) {
            subtitlesOnScreen.clear();
            return;
        }
        auto* manager = RE::SubtitleManager::GetSingleton();
        if (!manager) {
            return;
        }
        struct Line {
            RE::ObjectRefHandle speaker;
            std::string         text;
            float               distance;
            std::uint32_t       mark;
        };
        std::vector<Line> lines;
        {
            RE::BSSpinLockGuard lock(manager->lock);
            for (const auto& subtitle : manager->subtitles) {
                lines.push_back({subtitle.speaker, Text::from(subtitle.subtitle.c_str()), subtitle.targetDistance, subtitle.pad04});
            }
        }

        const auto            listenDistance = Config::get().listenDistance;
        std::set<std::string> onScreen;
        for (const auto& line : lines) {
            const auto reference = line.speaker.get();
            auto*      speaker = reference ? reference->As<RE::Actor>() : nullptr;
            if (!speaker || line.text.empty() || speaker->IsPlayerRef() || line.mark == AI_SUBTITLE_MARK) {
                continue;
            }
            auto key = ReferenceResolver::toRid(speaker->GetFormID()) + "|" + line.text;
            const bool isNew = !subtitlesOnScreen.contains(key);
            onScreen.insert(std::move(key));
            if (!isNew || line.distance >= listenDistance || !NpcRegistration::isAllowedKind(speaker)) {
                continue;
            }
            // Registering first (idempotent) lets the npc.add reach the server before the event.
            NpcRegistration::onActorLoaded(speaker);
            nlohmann::json payload = {{"text", Text::limit(line.text, MAX_TEXT_LENGTH)}, {"distance", line.distance}};
            if (speaker->IsGhost()) {
                payload["ghost"] = true;
            }
            send("ambient_dialogue", {{speaker, "speaker"}}, std::move(payload));
        }
        subtitlesOnScreen = std::move(onScreen);
    }

    void ContextEvents::onWeaponAction(RE::Actor* argActor, RE::TESForm* argWeapon, bool argDrawn) {
        // A short action identifier for the server plus a plain description for the NPCs.
        if (!argActor) {
            return;
        }
        const bool isPlayer = argActor->IsPlayerRef();
        if (!isPlayer && !NpcRegistration::isAllowedKind(argActor)) {
            return;
        }
        const auto actorName = Text::from(argActor->GetDisplayFullName());
        const auto weaponName = argWeapon ? Text::from(argWeapon->GetName()) : std::string();
        auto       description = (isPlayer ? std::string("The player") : actorName) + (argDrawn ? " draws " : " sheathes ");
        description += weaponName.empty() ? std::string(argDrawn ? "a weapon." : "their weapon.") : weaponName + ".";

        nlohmann::json payload = {{"action", argDrawn ? "draw_weapon" : "sheathe_weapon"}, {"description", description}};
        if (argWeapon) {
            payload["item_rid"] = ReferenceResolver::toRid(argWeapon->GetFormID());
            if (!weaponName.empty()) {
                payload["item_name"] = weaponName;
            }
        }
        if (!isPlayer) {
            NpcRegistration::onActorLoaded(argActor);
        }
        send(isPlayer ? "player.action" : "npc.action", {{argActor, "actor"}}, std::move(payload));
    }

    std::int64_t ContextEvents::currentGametm() {
        // Same meaning as the old plugin's "ts": real time in nanoseconds. The old code used
        // high_resolution_clock, which on MSVC counts from system boot; system_clock counts from 1970,
        // so the value keeps growing across reboots (Windows ticks are 100 ns, so it ends in 00).
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        return std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    }

    void ContextEvents::send(const char* argEventType, std::initializer_list<Character> argCharacters, nlohmann::json argPayload,
        const std::string& argChainId) {
        // The server refuses events for a playthrough it does not follow (409), so nothing is sent
        // while a save is still loading.
        if (!SaveState::isTimelineReady() || SaveState::playthroughId().empty()) {
            return;
        }
        auto characters = nlohmann::json::array();
        for (const auto& character : argCharacters) {
            if (character.actor) {
                characters.push_back({{"rid", ReferenceResolver::toRid(character.actor->GetFormID())}, {"role", character.role}});
            }
        }
        nlohmann::json body = {{"type", "context.event"}, {"playthrough_id", SaveState::playthroughId()}, {"event_type", argEventType},
            {"gamets", SaveState::currentGamets()}, {"gametm", currentGametm()}, {"characters_present", std::move(characters)},
            {"party", party()}, {"payload", std::move(argPayload)}};
        if (!argChainId.empty()) {
            body["chain_id"] = argChainId;
        }
        const std::string eventType = argEventType;
        if (ApiClient::get().post(EVENT_PATH, std::move(body), onRecorded)) {
            spdlog::info("context_event_queued event_type={}", eventType);
        }
    }

    nlohmann::json ContextEvents::party() {
        // Followers are player teammates; only actors loaded near the player are visible here, which
        // is where a follower normally is.
        auto  members = nlohmann::json::array();
        auto* processLists = RE::ProcessLists::GetSingleton();
        if (!processLists) {
            return members;
        }
        for (auto& handle : processLists->highActorHandles) {
            const auto actor = handle.get();
            if (actor && !actor->IsPlayerRef() && actor->IsPlayerTeammate()) {
                members.push_back({{"rid", ReferenceResolver::toRid(actor->GetFormID())}});
            }
        }
        return members;
    }

    void ContextEvents::onRecorded(const ApiResponse& argResponse) {
        // The event is stored even when some actors are unknown; registering them afterwards lets
        // the server link them on its own. Actor lookups must run on the game thread.
        if (argResponse.status != 200 || !argResponse.body.is_object()) {
            spdlog::warn("context_event_failed status={} error={} answer={}", argResponse.status, argResponse.error, argResponse.body.dump());
            return;
        }
        spdlog::info("context_event_recorded event_id={} event_type={}", argResponse.body.value("event_id", nlohmann::json()).dump(),
            argResponse.body.value("event_type", nlohmann::json()).dump());

        std::vector<RE::FormID> unknown;
        const auto unresolved = argResponse.body.find("unresolved_references");
        if (unresolved != argResponse.body.end() && unresolved->is_array()) {
            for (const auto& reference : *unresolved) {
                const auto rid = reference.is_object() ? reference.value("rid", nlohmann::json()) : nlohmann::json();
                const auto reason = reference.is_object() ? reference.value("reason", nlohmann::json()) : nlohmann::json();
                if (rid.is_string() && reason == "unknown_reference") {
                    try {
                        unknown.push_back(static_cast<RE::FormID>(std::stoul(rid.get<std::string>(), nullptr, 16)));
                    } catch (const std::exception&) {
                        spdlog::warn("context_unresolved_ignored rid={}", rid.dump());
                    }
                }
            }
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (unknown.empty() || !tasks) {
            return;
        }
        tasks->AddTask([unknown]() {
            for (const auto formId : unknown) {
                NpcRegistration::onActorLoaded(RE::TESForm::LookupByID<RE::Actor>(formId));
            }
        });
    }
}
