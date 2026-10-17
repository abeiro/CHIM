#include "SKSE/SKSE.h"

#include "transport.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>

namespace
{
	constexpr auto kDefaultUrl = "ws://127.0.0.1/ws";
	constexpr auto kIniPath = "Data/SKSE/Plugins/chim.ini";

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

	// Reads Url from the [Connection] section of chim.ini. Only that key is
	// recognised; a missing file or key keeps the default endpoint.
	std::string read_configured_url(chim::Log& a_log)
	{
		std::ifstream file(kIniPath);
		if (!file) {
			a_log.write("config_default", "reason=ini_not_found");
			return kDefaultUrl;
		}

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
			if (lower(trim(line.substr(0, equals))) == "url") {
				const auto value = trim(line.substr(equals + 1));
				if (!value.empty()) {
					a_log.write("config_loaded", "source=ini");
					return value;
				}
			}
		}
		a_log.write("config_default", "reason=url_not_set");
		return kDefaultUrl;
	}
}

// Plugin entry point. Opens <SKSE log dir>/chim.log, reads the endpoint and
// starts the receive worker, then returns without any network wait.
//
// Lifetime: the log and client are intentionally process-lifetime objects
// that are never destroyed. SKSE offers no plugin unload, and joining the
// worker from a DLL static destructor would run under the Windows loader
// lock during process exit. The OS ends the worker at process exit. Bounded
// stop/join is exercised by chim_probe instead.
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
	const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
	log->write("plugin_loaded", "name=" + std::string(plugin->GetName()) + " version=" + plugin->GetVersion().string("."));

	static auto* client = new chim::NotificationClient(read_configured_url(*log), *log, "dll_received");
	if (!client->start()) {
		log->write("plugin_transport_disabled");
	}
	return true;
}
