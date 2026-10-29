// chim.dll entry point: creates the plugin's process-lifetime objects in order and starts its
// workers. The settings come from chim.ini (PluginConfig); load, menu and cell events and the
// recovery step live in GameEvents; location and dialogue capture run as bounded game-thread
// tasks (GameCapture, GameTaskDispatcher, SkseTasks); the chat panel is ChatPanel, the master
// menu is MasterMenu, the status bar is StatusBar, the MiniHUD is MiniHud and voiced replies play
// through GameVoice. Native actions go through ActionBridge and ActionExecutor, which are
// installed only once the executor has a real handler; none exists yet.

#include "SKSE/SKSE.h"
#include <objbase.h>
#include <shellapi.h>

#include "chat.h"
#include "context.h"
#include "core/PluginConfig.h"
#include "features/actions/ActionBridge.h"
#include "features/chat/ChatPanel.h"
#include "features/voiceinput/WinMmCapture.h"
#include "features/menu/MasterMenu.h"
#include "features/minihud/MiniHud.h"
#include "features/status/StatusBar.h"
#include "features/voice/GameVoice.h"
#include "requests.h"
#include "skyrim/ActionExecutor.h"
#include "skyrim/GameCapture.h"
#include "skyrim/GameEvents.h"
#include "skyrim/GameState.h"
#include "skyrim/GameTaskDispatcher.h"
#include "skyrim/SkseTasks.h"
#include "transport.h"
#include "voice.h"

#include <string>

// Plugin entry point. Opens <SKSE log dir>/chim.log, reads the endpoints,
// registers for load messages, creates the local game context and starts the
// receive, request and context-publisher workers, then returns without any
// network wait.
//
// Lifetime: the log, task reporter, game state, game-task dispatcher, context, game voice, status bar, MiniHUD, chat panel,
// master menu, game events, sources, action executor and bridge, request handler, voice player, publisher, chat worker and client are intentionally process-lifetime objects that are never destroyed. SKSE
// offers no plugin unload, and joining workers from a DLL static destructor
// would run under the Windows loader lock during process exit. The OS ends the
// workers at process exit. Bounded stop/join is exercised by chim_probe instead.
SKSEPluginLoad(const SKSE::LoadInterface* argSkse) {
    SKSE::Init(argSkse);

    const auto logDirectory = SKSE::log::log_directory();
    if (!logDirectory) {
        return false;
    }

    static auto* log = new chim::Log(*logDirectory / "chim.log");
    if (!log->isOpen()) {
        return false;
    }
    const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
    log->write("plugin_loaded", "name=" + std::string(plugin->GetName()) + " version=" + plugin->GetVersion().string("."));

    // The task reporter registers itself as the dispatcher's failure-report instance.
    new chim::SkseTasks(*log);
    static auto* gameState = new chim::GameState();
    static auto* gameTasks = new chim::GameTaskDispatcher(chim::SkseTasks::schedule, chim::SkseTasks::reportEnqueueFailure, chim::SkseTasks::TASK_GRACE);

    // PluginConfig resolves and validates every server address; an empty one means that part stays off.
    const auto  config = chim::PluginConfig::load(chim::PluginConfig::DEFAULT_INI_PATH, *log);
    const auto& apiBase = config.apiBase;

    static auto* context = new chim::GameContext();
    log->write("game_instance", "game_instance_id=" + context->instanceId());

    // Created before the load listener, so every context and menu event finds them, and
    // the voice is bound to the chat panel before the request worker can start any voice.
    // The voice, chat panel and master menu receive the static recovery step before the game
    // events exist; constructing the game events last binds that step to the one instance.
    static auto* gameVoice = new chim::GameVoice(*gameState, *context, *log, chim::GameEvents::runDeferredGameWork);
    static auto* statusBar = new chim::StatusBar(*gameState, *context, *log);
    static auto* miniHud = new chim::MiniHud(*gameState, *context, *log);
    static auto* chatPanel = new chim::ChatPanel(*gameState, *context, *gameVoice, *log, chim::GameEvents::runDeferredGameWork);
    chatPanel->configureOpenMic(config);
    gameVoice->setTurnOwner(*chatPanel);
    chatPanel->setStatusBar(statusBar);
    static auto* masterMenu = new chim::MasterMenu(*gameState, *context, *chatPanel, *statusBar, *miniHud, *log, chim::GameEvents::runDeferredGameWork);
    chatPanel->configureAppearance(config);
    masterMenu->configureAppearance(config);
    statusBar->configureAppearance(config);
    miniHud->configureAppearance(config);
    // This feature owns one process-lifetime thread, matching the other plugin workers.
    // No destructor/join runs under the DLL loader lock; a blocked OS association is ended by process exit.
    // [Connection] always names an editor page, so an empty one was refused and shows as invalid_url.
    static auto* browserShortcut = new chim::BrowserShortcut(config.editorUrl, true, [](const std::string& destination) {
        const std::wstring url(destination.begin(), destination.end());
        const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(initialized)) { return false; }
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        // This dedicated thread has no message loop. Wait only here for shell activation, never on the game thread.
        info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.lpVerb = L"open";
        info.lpFile = url.c_str();
        info.nShow = SW_SHOWNORMAL;
        const bool opened = ShellExecuteExW(&info) != FALSE;
        CoUninitialize();
        return opened;
    }, []() { masterMenu->onBrowserResult(); });
    masterMenu->setControls(config);
    chatPanel->setVoiceInput(nullptr, config.voiceKey);
    masterMenu->setBrowserShortcut(browserShortcut);
    static auto* gameEvents = new chim::GameEvents(*gameState, *context, *chatPanel, *masterMenu, *gameVoice, *statusBar, *miniHud, *log, config.chatKey,
        config.menuKey);
    // Started after GameEvents is constructed, matching its documented order: the static instance is set before any worker starts.
    browserShortcut->start();

    const auto* messaging = SKSE::GetMessagingInterface();
    const bool  listening = messaging && messaging->RegisterListener(chim::GameEvents::onSkseMessage);

    // Without load tracking, queries and turns could not be fenced, so request handling stays off.
    chim::RequestHandler* requests = nullptr;
    if (!listening) {
        log->write("requests_disabled", "reason=no_load_messages");
    } else if (apiBase.empty()) {
        log->write("requests_disabled", "reason=connection_url_refused");
    } else {
        static auto* location = new chim::GameLocationSource(*gameState, *gameTasks);
        static auto* dialogue = new chim::GameDialogueSource(*gameState, *context, *gameTasks, *chatPanel);
        requests = new chim::RequestHandler(apiBase, *log, *location, *context, *dialogue);
        // The action bridge is installed, with its registration listener, only when the executor
        // implements a capability. It implements none yet, so action.ready stays refused at
        // receipt and nothing is captured, registered or claimed.
        static auto* actionExecutor = new chim::ActionExecutor(*gameState);
        static auto* actions = new chim::ActionBridge(*gameTasks, *context, *actionExecutor);
        const bool   actionsEnabled = !actions->capabilities().empty();
        if (actionsEnabled) {
            requests->setActions(actions);
        } else {
            log->write("actions_disabled", "reason=no_native_handlers");
        }
        auto* voice = new chim::VoicePlayer(apiBase, *log, gameVoice->engine(), chim::GameVoice::VOICE_CACHE_DIR, chim::GameVoice::VOICE_RESOURCE_PREFIX);
        // Installed even when its worker failed to start: a voiced reply then
        // still follows the voiced path and dispatch reports it not_spoken.
        if (!voice->start()) {
            log->write("voice_disabled", "reason=worker_start_failed");
        }
        gameVoice->setPlayer(voice);
        requests->setVoice(voice);
        if (!requests->start()) {
            requests = nullptr;
        } else {
            auto* publisher = new chim::ContextPublisher(apiBase, *log, *context);
            if (actionsEnabled) {
                publisher->setPublishedListener([requests](const chim::ContextSnapshot& argContext) { requests->onContextPublished(argContext); });
            }
            gameEvents->setPublisher(publisher);
            publisher->start();
            auto* chat = new chim::ChatWorker(apiBase, *log, [](const chim::ChatResult& argResult) { chatPanel->onWorkerResult(argResult); });
            chat->setProgressiveVoice(config.progressiveVoice);
            chat->setNarratorPresenter(dialogue);
            if (chat->start()) {
                chatPanel->setWorker(chat);
            }
            // No device is opened at startup. The deliberate configured Voice press owns all later work.
            auto* capture = new chim::WinMmCapture();
            auto* transcription = new chim::TranscriptionHttp(apiBase);
            auto* voiceClock = new chim::VoiceClock();
            auto* voiceInput = new chim::VoiceInput(*capture, *transcription, *voiceClock,
                []() { return chatPanel->onVoicePulse(); }, []() {
                    // OS-only watcher guard; it works even if the background game stops executing SKSE tasks.
                    DWORD process = 0;
                    const auto window = GetForegroundWindow();
                    return window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId();
                }, &voice->outputGate());
            if (voiceInput->start()) {
                chatPanel->setVoiceInput(voiceInput, config.voiceKey);
            } else {
                log->write("voice_input_unavailable", "reason=worker_start_failed");
            }
            // Process lifetime like the other workers; its notifier only queues a game-thread task.
            auto* details = new chim::NpcDetailsWorker(apiBase, *log, []() { masterMenu->onDetailsResult(); });
            if (details->start()) {
                masterMenu->setDetailsWorker(details);
            }
            // Reuse the bounded worker implementation with independent slots and a fixed activation route.
            auto* activation = new chim::NpcDetailsWorker(apiBase, *log, []() { masterMenu->onDetailsResult(); }, true);
            if (activation->start()) {
                masterMenu->setActivationWorker(activation);
            }
            // Explicit Custom-only edits use a separate bounded worker and fixed PATCH route.
            auto* custom = new chim::NpcDetailsWorker(apiBase, *log, []() { masterMenu->onDetailsResult(); }, false, true);
            if (custom->start()) { masterMenu->setCustomWorker(custom); }
            auto* settings = new chim::SettingsWorker(apiBase, *log, []() { masterMenu->onSettingsResult(); }, config.progressiveVoice);
            if (settings->start()) {
                masterMenu->setSettingsWorker(settings);
            }
            // Independent fixed PATCH instance; notifier only schedules game-thread recovery.
            auto* narration = new chim::SettingsWorker(apiBase, *log, []() { masterMenu->onSettingsResult(); }, config.progressiveVoice, true);
            if (narration->start()) { masterMenu->setNarrationWorker(narration); }
            auto* learned = new chim::LearnedWorker(apiBase, *log, []() { masterMenu->onDetailsResult(); });
            if (learned->start()) { masterMenu->setLearnedWorker(learned); }
            auto* diary = new chim::DiaryWorker(apiBase, *log, []() { masterMenu->onDetailsResult(); });
            if (diary->start()) { masterMenu->setDiaryWorker(diary); }
            auto* history = new chim::HistoryWorker(apiBase, *log, []() { masterMenu->onHistoryResult(); });
            if (history->start()) {
                masterMenu->setHistoryWorker(history);
            }
            log->write("requests_enabled");
        }
    }

    // A refused Url leaves receipt off instead of trying the default server.
    if (config.webSocketUrl.empty()) {
        log->write("plugin_transport_disabled", "reason=connection_url_refused");
        return true;
    }
    static auto* client = new chim::NotificationClient(config.webSocketUrl, *log, "dll_received", requests);
    if (!client->start()) {
        log->write("plugin_transport_disabled");
    }
    return true;
}
