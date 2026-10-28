// Game event routing. See GameEvents.h.

#include "skyrim/GameEvents.h"

#include "features/references/ReferenceResolver.h"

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
        // TESDataHandler is engine data, so the manifest is built on the game thread.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::error("plugin_manifest_skipped reason=no_task_interface");
            return;
        }
        tasks->AddTask([]() { ReferenceResolver::sendPluginManifestIfDataLoaded(); });
    }

    void GameEvents::onServerMessage(const nlohmann::json& argMessage) {
        // Messages are already logged by ServerSocket. Handlers for each message type are added
        // here; anything that touches the game goes through SKSE::GetTaskInterface()->AddTask.
        static_cast<void>(argMessage);
    }

    void GameEvents::onSkseMessage(SKSE::MessagingInterface::Message* argMessage) {
        // The plugin manifest is sent when the load order is known and again for every new game or
        // loaded save, so a restarted server learns it before the session sends any rid.
        if (!argMessage) {
            return;
        }
        switch (argMessage->type) {
            case SKSE::MessagingInterface::kDataLoaded:
                spdlog::info("game_data_loaded");
                registerScriptEvents();
                ReferenceResolver::sendPluginManifest();
                break;
            case SKSE::MessagingInterface::kNewGame:
            case SKSE::MessagingInterface::kPostLoadGame:
                ReferenceResolver::sendPluginManifest();
                break;
            default:
                break;
        }
    }

    void GameEvents::registerScriptEvents() {
        // Every script event the plugin listens to is added here, one line each, for example:
        //   listen<RE::TESActivateEvent>([](const RE::TESActivateEvent& argEvent) { ... });
        // None is needed yet.
        if (!RE::ScriptEventSourceHolder::GetSingleton()) {
            spdlog::error("script_events_disabled reason=no_event_source_holder");
            return;
        }
        spdlog::info("script_events_registered count=0");
    }
}
