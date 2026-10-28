// Context events. See ContextEvents.h.

#include "features/context/ContextEvents.h"

#include "core/Config.h"
#include "core/Text.h"
#include "features/npcs/NpcRegistration.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"

#include <chrono>
#include <system_error>
#include <thread>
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

    void ContextEvents::startSubtitleWatch() {
        // The watcher only queues a game-thread task; it never touches game objects itself. Like the
        // other workers it is detached for the life of the process, so nothing joins it at exit.
        try {
            std::thread([]() {
                while (true) {
                    std::this_thread::sleep_for(SUBTITLE_POLL);
                    if (const auto* tasks = SKSE::GetTaskInterface()) {
                        tasks->AddTask([]() { scanSubtitles(); });
                    }
                }
            }).detach();
        } catch (const std::system_error& argError) {
            spdlog::error("subtitle_watch_disabled reason=thread_start_failed code={}", argError.code().value());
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
        // Placeholder scale until the server confirms what gametm means: Unix time in milliseconds.
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    }

    void ContextEvents::send(const char* argEventType, std::initializer_list<Character> argCharacters, nlohmann::json argPayload) {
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
