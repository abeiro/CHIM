// Skyrim game events, context updates and the recovery step (see GameEvents.h).

#include "skyrim/GameEvents.h"

#include <string>
#include <string_view>

namespace chim {
    GameEvents* GameEvents::memberInstance = nullptr;

    // Called once, after the game voice and chat panel exist and before the SKSE listener
    // is registered or any worker starts, so later readers see the pointer.
    GameEvents::GameEvents(GameState& argGameState, GameContext& argContext, ChatPanel& argChatPanel, GameVoice& argVoice, Log& argLog, std::uint32_t argChatKey) :
        memberGameState(argGameState), memberContext(argContext), memberChatPanel(argChatPanel), memberVoice(argVoice), memberLog(argLog), memberChatKey(argChatKey) {
        memberInstance = this;
    }

    // Forwards to the instance; SKSE only delivers messages after the listener was
    // registered, which happens after the instance exists.
    void GameEvents::onSkseMessage(SKSE::MessagingInterface::Message* argMsg) {
        if (memberInstance && argMsg) {
            memberInstance->handleMessage(*argMsg);
        }
    }

    // Forwards to the instance; nothing is owed before it exists.
    void GameEvents::runDeferredGameWork() {
        if (memberInstance) {
            memberInstance->applyDeferredWork();
        }
    }

    // A changed or forced context records a new revision, then wakes the publisher,
    // closes a stale chat panel and stops a reply that is being spoken.
    void GameEvents::updateContext(const char* argReason, bool argForce) {
        const bool ready = memberGameState.contextReady();
        if (argForce || ready != memberContext.ready()) {
            memberContext.change(ready, memberGameState.loadGeneration(), argReason);
            memberLog.write("context_changed", "context_revision=" + std::to_string(memberContext.revision()) + " state=" + (ready ? "ready" : "not_ready") +
                                               " reason=" + argReason + " load_generation=" + std::to_string(memberGameState.loadGeneration()));
            if (memberPublisher) {
                memberPublisher->wake();
            }
            // A changed context closes the chat panel before anything stale is shown.
            memberChatPanel.checkContext();
            // ...and stops a reply that is being spoken.
            memberVoice.step();
        }
    }

    // Menu events are frequent game-thread callbacks, so earlier work that could not be
    // queued is applied here at the latest, before this menu change is handled.
    RE::BSEventNotifyControl GameEvents::MenuSink::ProcessEvent(const RE::MenuOpenCloseEvent* argEvent, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) {
        if (!argEvent) {
            return RE::BSEventNotifyControl::kContinue;
        }
        memberOwner.applyDeferredWork();
        const char*            raw = argEvent->menuName.c_str();
        const std::string_view name = raw ? raw : "";
        if (name == RE::MainMenu::MENU_NAME) {
            memberOwner.memberGameState.setMainMenuOpen(argEvent->opening);
            memberOwner.updateContext("main_menu", argEvent->opening);
        } else if (name == RE::LoadingMenu::MENU_NAME) {
            memberOwner.memberGameState.setLoadingMenuOpen(argEvent->opening);
            // Opening invalidates at once; closing starts a new revision for the new area.
            memberOwner.updateContext(argEvent->opening ? "loading" : "loaded", true);
        }
        memberOwner.memberChatPanel.onMenu(name, argEvent->opening);
        memberOwner.memberVoice.onMenu(name, argEvent->opening);
        return RE::BSEventNotifyControl::kContinue;
    }

    // Only a cell entry by the player that the load state accepts as a new cell counts.
    RE::BSEventNotifyControl GameEvents::PlayerCellSink::ProcessEvent(const RE::BGSActorCellEvent* argEvent, RE::BSTEventSource<RE::BGSActorCellEvent>*) {
        if (argEvent && argEvent->flags.get() == RE::BGSActorCellEvent::CellFlag::kEnter && memberOwner.memberGameState.enterCell(argEvent->cellID)) {
            if (memberOwner.memberContext.ready()) {
                memberOwner.updateContext("cell_changed", true);
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    // DataLoaded arrives once, so each sink is registered at most once. A missing UI or
    // player singleton leaves that sink unregistered and is reported in the log line.
    void GameEvents::registerEventSinks() {
        bool menus = false;
        bool cells = false;
        if (auto* ui = RE::UI::GetSingleton()) {
            memberGameState.setMainMenuOpen(ui->IsMenuOpen(RE::MainMenu::MENU_NAME));
            memberGameState.setLoadingMenuOpen(ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME));
            ui->AddEventSink<RE::MenuOpenCloseEvent>(&memberMenuSink);
            menus = true;
        }
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            player->AsBGSActorCellEventSource()->AddEventSink(&memberCellSink);
            cells = true;
        }
        memberLog.write("context_events_registered", std::string("menus=") + (menus ? "1" : "0") + " cells=" + (cells ? "1" : "0"));
    }

    // DataLoaded registers the sinks and then the chat panel; load and new-game messages
    // move the load generation, log it and record a new context revision.
    void GameEvents::handleMessage(const SKSE::MessagingInterface::Message& argMsg) {
        switch (argMsg.type) {
        case SKSE::MessagingInterface::kDataLoaded:
            registerEventSinks();
            memberChatPanel.init(memberChatKey);
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            memberGameState.beginLoad();
            memberLog.write("game_load_started", "load_generation=" + std::to_string(memberGameState.loadGeneration()));
            updateContext("load_started", true);
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
            // data is non-null when the load succeeded.
            memberGameState.finishLoad(argMsg.data != nullptr);
            memberLog.write("game_loaded", "load_generation=" + std::to_string(memberGameState.loadGeneration()) + " success=" + (memberGameState.gameLoaded() ? "1" : "0"));
            updateContext("loaded", true);
            break;
        case SKSE::MessagingInterface::kNewGame:
            memberGameState.beginNewGame();
            memberLog.write("game_new", "load_generation=" + std::to_string(memberGameState.loadGeneration()));
            updateContext("new_game", true);
            break;
        default:
            break;
        }
    }

    // Applies the owed work in the order those tasks would have run. Called from menu
    // events, the chat key, chat commands and voice endings. Every item keeps its own
    // checks: the DOM-ready only marks the current view, a voice ending touches only its
    // exact turn, and the context check and render use the current state.
    void GameEvents::applyDeferredWork() {
        memberChatPanel.applyDeferredDomReady();
        memberVoice.applyDeferredEnds();
        memberChatPanel.applyDeferredCheck();
        memberChatPanel.applyDeferredRender();
    }
}
