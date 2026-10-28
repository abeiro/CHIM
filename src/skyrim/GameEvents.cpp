// Game event routing. See GameEvents.h.

#include "skyrim/GameEvents.h"

#include "core/AgentRegistry.h"
#include "features/context/ContextEvents.h"
#include "features/npcs/NpcRegistration.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "skyrim/TopicInfoEvent.h"

namespace chim {
    bool GameEvents::start() {
        // SKSE delivers its lifecycle messages to this listener on the game's main thread.
        const auto* messaging = SKSE::GetMessagingInterface();
        if (!messaging || !messaging->RegisterListener(onSkseMessage)) {
            spdlog::error("game_events_disabled reason=no_messaging_interface");
            return false;
        }
        return true;
    }

    void GameEvents::onServerConnected() {
        // TESDataHandler is engine data, so the manifest is built on the game thread. NPCs are
        // resent in the same task, after the manifest, so the server knows the load order first.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::error("plugin_manifest_skipped reason=no_task_interface");
            return;
        }
        tasks->AddTask([]() {
            ReferenceResolver::sendPluginManifestIfDataLoaded();
            NpcRegistration::sendUnfinished();
        });
    }

    void GameEvents::onServerMessage(const nlohmann::json& argMessage) {
        // Messages are already logged by ServerSocket. Server results arrive as
        // {"type":"notification","data":{"type":...}}; each data type is routed here. Handlers that
        // touch the game must go through SKSE::GetTaskInterface()->AddTask.
        const auto data = argMessage.find("data");
        if (argMessage.value("type", nlohmann::json()) != "notification" || data == argMessage.end() || !data->is_object()) {
            return;
        }
        const auto type = data->value("type", nlohmann::json());
        if (type == "npc.add.result") {
            NpcRegistration::onResult(*data);
        }
    }

    void GameEvents::onSkseMessage(SKSE::MessagingInterface::Message* argMessage) {
        // The plugin manifest is sent when the load order is known and again for every new game or
        // loaded save, so a restarted server learns it before the session sends any rid. Known NPCs
        // are forgotten before each game starts, and the actors already loaded are scanned after it.
        if (!argMessage) {
            return;
        }
        switch (argMessage->type) {
            case SKSE::MessagingInterface::kDataLoaded:
                spdlog::info("game_data_loaded");
                registerScriptEvents();
                ReferenceResolver::sendPluginManifest();
                break;
            case SKSE::MessagingInterface::kPreLoadGame:
                AgentRegistry::get().clear();
                break;
            case SKSE::MessagingInterface::kNewGame:
                // The save timeline message goes first, so every later request belongs to this game.
                AgentRegistry::get().clear();
                SaveState::onNewGame();
                ReferenceResolver::sendPluginManifest();
                NpcRegistration::sendUnfinished();
                break;
            case SKSE::MessagingInterface::kPostLoadGame:
                // data is true when the save loaded; after a failed load the game state is unchanged.
                if (!argMessage->data) {
                    spdlog::warn("game_load_failed");
                    break;
                }
                SaveState::onGameLoaded();
                ReferenceResolver::sendPluginManifest();
                NpcRegistration::sendUnfinished();
                NpcRegistration::scanLoadedActors();
                break;
            default:
                break;
        }
    }

    void GameEvents::registerScriptEvents() {
        // Every script event the plugin listens to is added here, one line each.
        if (!RE::ScriptEventSourceHolder::GetSingleton()) {
            spdlog::error("script_events_disabled reason=no_event_source_holder");
            return;
        }

        // A reference's 3D was loaded: if it is an actor, it may be an NPC the player is meeting.
        listen<RE::TESObjectLoadedEvent>([](const RE::TESObjectLoadedEvent& argEvent) {
            if (argEvent.loaded) {
                NpcRegistration::onActorLoaded(RE::TESForm::LookupByID<RE::Actor>(argEvent.formID));
            }
        });

        // The player moved into another named location.
        listen<RE::TESActorLocationChangeEvent>([](const RE::TESActorLocationChangeEvent& argEvent) {
            if (argEvent.actor && argEvent.actor->IsPlayerRef()) {
                ContextEvents::onPlayerLocationChanged(argEvent.newLoc);
            }
        });

        // An actor began or finished a dialogue line: the moment to read dialogue menu lines and
        // ambient subtitles.
        listen<RE::TESTopicInfoEvent>([](const RE::TESTopicInfoEvent& argEvent) {
            ContextEvents::onTopicInfo(argEvent.type == RE::TESTopicInfoEvent::TopicInfoEventType::kTopicEnd);
        });

        // The dialogue menu opened: a new vanilla conversation starts. The UI sends this on the main thread.
        if (auto* ui = RE::UI::GetSingleton()) {
            ui->AddEventSink<RE::MenuOpenCloseEvent>(new CallbackEventSink<RE::MenuOpenCloseEvent>([](const RE::MenuOpenCloseEvent& argEvent) {
                if (argEvent.opening && argEvent.menuName == RE::DialogueMenu::MENU_NAME) {
                    ContextEvents::onDialogueMenuOpened();
                }
            }));
        } else {
            spdlog::warn("menu_events_disabled reason=no_ui");
        }

        // Weapon draw and sheathe come from SKSE's action events, which the game may send from an
        // animation thread. Only IDs are copied here; the actor is read later on the game thread.
        if (auto* actions = SKSE::GetActionEventSource()) {
            actions->AddEventSink(new CallbackEventSink<SKSE::ActionEvent>([](const SKSE::ActionEvent& argEvent) {
                const bool drawn = argEvent.type == SKSE::ActionEvent::Type::kEndDraw;
                if ((!drawn && argEvent.type != SKSE::ActionEvent::Type::kEndSheathe) || !argEvent.actor) {
                    return;
                }
                const auto  actorHandle = argEvent.actor->GetHandle();
                const auto  weaponId = argEvent.sourceForm ? argEvent.sourceForm->GetFormID() : 0;
                const auto* tasks = SKSE::GetTaskInterface();
                if (!tasks) {
                    return;
                }
                tasks->AddTask([actorHandle, weaponId, drawn]() {
                    if (const auto actor = actorHandle.get()) {
                        ContextEvents::onWeaponAction(actor.get(), weaponId ? RE::TESForm::LookupByID(weaponId) : nullptr, drawn);
                    }
                });
            }));
        } else {
            spdlog::warn("action_events_disabled reason=no_action_event_source");
        }

        spdlog::info("script_events_registered count=5");
    }
}
