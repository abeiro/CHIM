// chim.dll entry point: creates the plugin's process-lifetime objects in order and starts its
// workers. The settings come from chim.ini (PluginConfig); load, menu and cell events and the
// recovery step live in GameEvents; location and dialogue capture run as bounded game-thread
// tasks (GameCapture, GameTaskDispatcher, SkseTasks); the chat panel is ChatPanel and voiced
// replies play through GameVoice.

#include "SKSE/SKSE.h"

#include "chat.h"
#include "context.h"
#include "core/PluginConfig.h"
#include "features/chat/ChatPanel.h"
#include "features/voice/GameVoice.h"
#include "requests.h"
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
// Lifetime: the log, task reporter, game state, game-task dispatcher, context, game voice, chat panel,
// game events, sources, request handler, voice player, publisher, chat worker and client are intentionally process-lifetime objects that are never destroyed. SKSE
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

    const auto config = chim::PluginConfig::load(chim::PluginConfig::DEFAULT_INI_PATH, *log);
    const auto apiBase = config.apiUrl.empty() ? chim::apiBaseFromWsUrl(config.url) : chim::validateApiBase(config.apiUrl);

    static auto* context = new chim::GameContext();
    log->write("game_instance", "game_instance_id=" + context->instanceId());

    // Created before the load listener, so every context and menu event finds them, and
    // the voice is bound to the chat panel before the request worker can start any voice.
    // The voice and chat panel receive the static recovery step before the game events
    // exist; constructing the game events last binds that step to the one instance.
    static auto* gameVoice = new chim::GameVoice(*gameState, *context, *log, chim::GameEvents::runDeferredGameWork);
    static auto* chatPanel = new chim::ChatPanel(*gameState, *context, *gameVoice, *log, chim::GameEvents::runDeferredGameWork);
    gameVoice->setTurnOwner(*chatPanel);
    static auto* gameEvents = new chim::GameEvents(*gameState, *context, *chatPanel, *gameVoice, *log, config.chatKey);

    const auto* messaging = SKSE::GetMessagingInterface();
    const bool  listening = messaging && messaging->RegisterListener(chim::GameEvents::onSkseMessage);

    // Without load tracking, queries and turns could not be fenced, so request handling stays off.
    chim::RequestHandler* requests = nullptr;
    if (!listening) {
        log->write("requests_disabled", "reason=no_load_messages");
    } else if (apiBase.empty()) {
        log->write("requests_disabled", "reason=api_url_must_be_plain_http_host_port");
    } else {
        static auto* location = new chim::GameLocationSource(*gameState, *gameTasks);
        static auto* dialogue = new chim::GameDialogueSource(*gameState, *context, *gameTasks, *chatPanel);
        requests = new chim::RequestHandler(apiBase, *log, *location, *context, *dialogue);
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
            gameEvents->setPublisher(publisher);
            publisher->start();
            auto* chat = new chim::ChatWorker(apiBase, *log, [](const chim::ChatResult& argResult) { chatPanel->onWorkerResult(argResult); });
            if (chat->start()) {
                chatPanel->setWorker(chat);
            }
            log->write("requests_enabled", "api_base=" + chim::escapeControls(apiBase));
        }
    }

    static auto* client = new chim::NotificationClient(config.url, *log, "dll_received", requests);
    if (!client->start()) {
        log->write("plugin_transport_disabled");
    }
    return true;
}
