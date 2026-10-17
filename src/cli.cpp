// chim_probe: standalone diagnostic that runs the same NotificationClient and
// RequestHandler as chim.dll outside Skyrim. It proves server-to-C++ delivery
// and the diagnostic fetch path only; it says nothing about behaviour inside
// the game. Player-location queries are answered with a clearly labelled
// NOT_IN_GAME failure, never with invented coordinates.

#include "requests.h"
#include "transport.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

namespace
{
	std::atomic<bool> g_interrupted{ false };

	extern "C" void on_interrupt(int)
	{
		g_interrupted = true;
	}

	class NotInGameSource final : public chim::LocationSource
	{
	public:
		chim::LoadContext load_context() override
		{
			return {};
		}

		chim::CaptureOutcome capture(const chim::LoadContext&, std::chrono::milliseconds) override
		{
			chim::CaptureOutcome outcome;
			outcome.errorCode = "NOT_IN_GAME";
			outcome.errorMessage = "chim_probe is not Skyrim; no location was captured";
			return outcome;
		}
	};
}

int main(int argc, char* argv[])
{
	if (argc < 3 || argc > 5) {
		std::fprintf(stderr, "usage: chim_probe <ws://host:port/path> <log-file> [runtime-seconds] [http://api-host:port]\n"
							 "Runs until Ctrl+C, or for runtime-seconds (1-86400; 0 = until Ctrl+C).\n"
							 "The API base defaults to http:// plus the WebSocket URL's host and port.\n");
		return 2;
	}

	long runtimeSeconds = 0;
	if (argc >= 4) {
		char* end = nullptr;
		runtimeSeconds = std::strtol(argv[3], &end, 10);
		if (end == argv[3] || *end != '\0' || runtimeSeconds < 0 || runtimeSeconds > 86400) {
			std::fprintf(stderr, "runtime-seconds must be an integer from 0 to 86400\n");
			return 2;
		}
	}
	const auto apiBase = argc == 5 ? chim::validate_api_base(argv[4]) : chim::api_base_from_ws_url(argv[1]);
	if (apiBase.empty()) {
		std::fprintf(stderr, "invalid API base; use http://host:port (or a ws:// URL to derive it from)\n");
		return 2;
	}

	chim::Log log(argv[2]);
	if (!log.is_open()) {
		std::fprintf(stderr, "cannot open log file\n");
		return 1;
	}
	log.write("cli_started", "runtime_s=" + std::to_string(runtimeSeconds) + " api_base=" + chim::escape_controls(apiBase));

	std::signal(SIGINT, on_interrupt);

	NotInGameSource      source;
	chim::RequestHandler requests(apiBase, log, source);
	chim::NotificationClient client(argv[1], log, "cli_received", &requests);
	if (!client.start()) {
		std::fprintf(stderr, "invalid URL; only plain ws:// URLs are supported\n");
		return 1;
	}

	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(runtimeSeconds);
	while (!g_interrupted && (runtimeSeconds == 0 || std::chrono::steady_clock::now() < deadline)) {
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}

	// Exercises the bounded stop/join path outside any loader lock.
	const auto stopBegin = std::chrono::steady_clock::now();
	client.stop();
	const auto stopMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - stopBegin).count();
	log.write("cli_stopped", std::string("reason=") + (g_interrupted ? "interrupt" : "runtime") + " stop_ms=" + std::to_string(stopMs));
	return 0;
}
