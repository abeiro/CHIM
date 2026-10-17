// chim_probe: standalone diagnostic that runs the same NotificationClient as
// chim.dll outside Skyrim. It proves server-to-C++ WebSocket delivery only;
// it says nothing about behaviour inside the game.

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
}

int main(int argc, char* argv[])
{
	if (argc < 3 || argc > 4) {
		std::fprintf(stderr, "usage: chim_probe <ws://host:port/path> <log-file> [runtime-seconds]\n"
							 "Runs until Ctrl+C, or for runtime-seconds (1-86400) when given.\n");
		return 2;
	}

	long runtimeSeconds = 0;
	if (argc == 4) {
		char* end = nullptr;
		runtimeSeconds = std::strtol(argv[3], &end, 10);
		if (end == argv[3] || *end != '\0' || runtimeSeconds < 1 || runtimeSeconds > 86400) {
			std::fprintf(stderr, "runtime-seconds must be an integer from 1 to 86400\n");
			return 2;
		}
	}

	chim::Log log(argv[2]);
	if (!log.is_open()) {
		std::fprintf(stderr, "cannot open log file\n");
		return 1;
	}
	log.write("cli_started", "runtime_s=" + std::to_string(runtimeSeconds));

	std::signal(SIGINT, on_interrupt);

	chim::NotificationClient client(argv[1], log, "cli_received");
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
