#include "SKSE/SKSE.h"

#include "requests.h"
#include "transport.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace
{
	constexpr auto kDefaultUrl = "ws://127.0.0.1/ws";
	constexpr auto kIniPath = "Data/SKSE/Plugins/chim.ini";

	struct Config
	{
		std::string url = kDefaultUrl;
		std::string apiUrl;  // empty: derived from url
	};

	std::string trim(const std::string& a_text)
	{
		const auto first = a_text.find_first_not_of(" \t\r\n");
		if (first == std::string::npos) {
			return {};
		}
		const auto last = a_text.find_last_not_of(" \t\r\n");
		return a_text.substr(first, last - first + 1);
	}

	std::string lower(std::string a_text)
	{
		std::ranges::transform(a_text, a_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return a_text;
	}

	// Reads Url and ApiUrl from the [Connection] section of chim.ini. Only
	// those keys are recognised; a missing file or key keeps the defaults.
	Config read_config(chim::Log& a_log)
	{
		Config        config;
		std::ifstream file(kIniPath);
		if (!file) {
			a_log.write("config_default", "reason=ini_not_found");
			return config;
		}

		bool        urlSet = false;
		std::string section;
		std::string line;
		while (std::getline(file, line)) {
			line = trim(line);
			if (line.empty() || line.front() == ';' || line.front() == '#') {
				continue;
			}
			if (line.front() == '[' && line.back() == ']') {
				section = lower(trim(line.substr(1, line.size() - 2)));
				continue;
			}
			const auto equals = line.find('=');
			if (section != "connection" || equals == std::string::npos) {
				continue;
			}
			const auto key = lower(trim(line.substr(0, equals)));
			const auto value = trim(line.substr(equals + 1));
			if (value.empty()) {
				continue;
			}
			if (key == "url") {
				config.url = value;
				urlSet = true;
			} else if (key == "apiurl") {
				config.apiUrl = value;
			}
		}
		if (urlSet) {
			a_log.write("config_loaded", "source=ini");
		} else {
			a_log.write("config_default", "reason=url_not_set");
		}
		return config;
	}

	// Load state. Written only by SKSE messages on the game thread; read by
	// the network worker and by capture tasks. The generation changes on every
	// load or new game, so a capture scheduled before a load cannot report the
	// next game's state.
	std::atomic<std::uint32_t> g_loadGeneration{ 0 };
	std::atomic<bool>          g_gameLoaded{ false };
	// At most one capture task may be queued on the game thread at a time.
	std::atomic<bool>          g_captureQueued{ false };
	chim::Log*                 g_log = nullptr;

	void on_skse_message(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPreLoadGame:
			g_gameLoaded = false;
			++g_loadGeneration;
			g_log->write("game_load_started", "load_generation=" + std::to_string(g_loadGeneration.load()));
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
			// data is non-null when the load succeeded.
			g_gameLoaded = a_msg->data != nullptr;
			g_log->write("game_loaded", "load_generation=" + std::to_string(g_loadGeneration.load()) + " success=" + (g_gameLoaded ? "1" : "0"));
			break;
		case SKSE::MessagingInterface::kNewGame:
			++g_loadGeneration;
			g_gameLoaded = true;
			g_log->write("game_new", "load_generation=" + std::to_string(g_loadGeneration.load()));
			break;
		default:
			break;
		}
	}

	// Shared between the worker and one game-thread task, and owned by both,
	// so a task that runs after the worker gave up still touches valid memory.
	struct CaptureSlot
	{
		std::mutex              mutex;
		std::condition_variable done;
		bool                    finished = false;
		bool                    abandoned = false;
		chim::CaptureOutcome    outcome;
	};

	chim::CaptureOutcome failure(const char* a_code, const char* a_message)
	{
		chim::CaptureOutcome outcome;
		outcome.errorCode = a_code;
		outcome.errorMessage = a_message;
		return outcome;
	}

	std::optional<std::string> form_name(const RE::TESForm* a_form)
	{
		const char* name = a_form->GetName();
		if (!name || *name == '\0') {
			return std::nullopt;
		}
		return std::string(name);
	}

	// Game thread only and read-only: nothing in the game is changed. Load
	// state and menus are checked before any game object is dereferenced.
	chim::CaptureOutcome read_player_location(std::uint32_t a_generation)
	{
		if (g_loadGeneration.load() != a_generation) {
			return failure("LOAD_CHANGED", "a game load started after the query was received");
		}
		if (!g_gameLoaded.load()) {
			return failure("GAME_NOT_READY", "no game is loaded");
		}
		auto* ui = RE::UI::GetSingleton();
		if (!ui || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
			return failure("GAME_NOT_READY", "main menu or loading screen is open");
		}
		const auto* player = RE::PlayerCharacter::GetSingleton();
		const auto* cell = player ? player->GetParentCell() : nullptr;
		if (!cell) {
			return failure("GAME_NOT_READY", "player is not in a cell");
		}
		const auto position = player->GetPosition();
		if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
			return failure("GAME_NOT_READY", "player position is not available");
		}

		chim::CaptureOutcome outcome;
		auto&                loc = outcome.location;
		loc.cell = { cell->GetFormID(), form_name(cell) };
		loc.interior = cell->IsInteriorCell();
		if (const auto* worldspace = player->GetWorldspace()) {
			loc.worldspace = chim::FormRef{ worldspace->GetFormID(), form_name(worldspace) };
		}
		if (const auto* location = player->GetCurrentLocation()) {
			loc.location = chim::FormRef{ location->GetFormID(), form_name(location) };
		}
		loc.x = position.x;
		loc.y = position.y;
		loc.z = position.z;
		loc.loadGeneration = a_generation;
		return outcome;
	}

	// Schedules one read-only capture through the SKSE task interface and waits
	// on the network worker for at most a_wait. The game thread never waits for
	// the worker, HTTP or sockets.
	class GameLocationSource final : public chim::LocationSource
	{
	public:
		// Atomics only. The generation is read before the loaded flag: a load
		// start clears the flag before incrementing and a new game increments
		// before setting it, so a snapshot can never pair a new generation with
		// a stale "loaded", and any later load changes the generation.
		chim::LoadContext load_context() override
		{
			chim::LoadContext context;
			context.generation = g_loadGeneration.load();
			context.loaded = g_gameLoaded.load();
			return context;
		}

		chim::CaptureOutcome capture(const chim::LoadContext& a_context, std::chrono::milliseconds a_wait) override
		{
			const auto* tasks = SKSE::GetTaskInterface();
			if (!tasks) {
				return failure("INTERNAL_ERROR", "SKSE task interface is unavailable");
			}
			if (g_loadGeneration.load() != a_context.generation) {
				return failure("LOAD_CHANGED", "a game load started after the query was received");
			}
			if (!a_context.loaded || !g_gameLoaded.load()) {
				return failure("GAME_NOT_READY", "no game was loaded when the query was received");
			}
			bool expected = false;
			if (!g_captureQueued.compare_exchange_strong(expected, true)) {
				return failure("CAPTURE_BUSY", "an earlier capture has not run on the game thread yet");
			}

			// The game-thread task re-checks this generation before reading anything.
			const auto generation = a_context.generation;
			auto       slot = std::make_shared<CaptureSlot>();
			try {
				tasks->AddTask([slot, generation]() {
					bool abandoned = false;
					{
						std::lock_guard lock(slot->mutex);
						abandoned = slot->abandoned;
					}
					if (!abandoned) {
						chim::CaptureOutcome outcome;
						try {
							outcome = read_player_location(generation);
						} catch (...) {
							outcome = failure("INTERNAL_ERROR", "capture failed on the game thread");
						}
						{
							std::lock_guard lock(slot->mutex);
							slot->outcome = std::move(outcome);
							slot->finished = true;
						}
						slot->done.notify_all();
					}
					g_captureQueued = false;
				});
			} catch (...) {
				g_captureQueued = false;
				return failure("INTERNAL_ERROR", "could not schedule the capture");
			}

			std::unique_lock lock(slot->mutex);
			if (!slot->done.wait_for(lock, a_wait, [&]() { return slot->finished; })) {
				// The task may still run later; it sees this flag and reads nothing.
				slot->abandoned = true;
				return failure("CAPTURE_TIMEOUT", "the game thread did not run the capture in time");
			}
			return slot->outcome;
		}
	};
}

// Plugin entry point. Opens <SKSE log dir>/chim.log, reads the endpoints,
// registers for load messages and starts the receive worker, then returns
// without any network wait.
//
// Lifetime: the log, location source, request handler and client are
// intentionally process-lifetime objects that are never destroyed. SKSE offers
// no plugin unload, and joining the worker from a DLL static destructor would
// run under the Windows loader lock during process exit. The OS ends the
// worker at process exit. Bounded stop/join is exercised by chim_probe instead.
SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);

	const auto logDirectory = SKSE::log::log_directory();
	if (!logDirectory) {
		return false;
	}

	static auto* log = new chim::Log(*logDirectory / "chim.log");
	if (!log->is_open()) {
		return false;
	}
	g_log = log;
	const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
	log->write("plugin_loaded", "name=" + std::string(plugin->GetName()) + " version=" + plugin->GetVersion().string("."));

	const auto config = read_config(*log);
	const auto apiBase = config.apiUrl.empty() ? chim::api_base_from_ws_url(config.url) : chim::validate_api_base(config.apiUrl);

	const auto* messaging = SKSE::GetMessagingInterface();
	const bool  listening = messaging && messaging->RegisterListener(on_skse_message);

	// Without load tracking, queries could not be guarded, so request handling stays off.
	chim::RequestHandler* requests = nullptr;
	if (!listening) {
		log->write("requests_disabled", "reason=no_load_messages");
	} else if (apiBase.empty()) {
		log->write("requests_disabled", "reason=api_url_must_be_plain_http_host_port");
	} else {
		static auto* source = new GameLocationSource();
		requests = new chim::RequestHandler(apiBase, *log, *source);
		log->write("requests_enabled", "api_base=" + chim::escape_controls(apiBase));
	}

	static auto* client = new chim::NotificationClient(config.url, *log, "dll_received", requests);
	if (!client->start()) {
		log->write("plugin_transport_disabled");
	}
	return true;
}
