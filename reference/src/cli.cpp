// chim_probe: standalone diagnostic that runs the same NotificationClient,
// RequestHandler and ContextPublisher as chim.dll outside Skyrim. It proves
// server-to-C++ delivery and the HTTP paths only; it says nothing about
// behaviour inside the game. Player-location queries are answered with a
// clearly labelled NOT_IN_GAME failure, dialogue captures fail with
// NOT_IN_GAME and replies are reported not_presented NOT_IN_GAME; nothing is
// ever invented. Native actions are off unless --simulate-actions names a fixture of
// two server-known NPCs: the real action bridge then runs against a simulated game
// world, only with loopback servers, and every outcome it reports says SIMULATED.

#include "context.h"
#include "features/actions/ActionSimulation.h"
#include "requests.h"
#include "transport.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {
    std::atomic<bool> globalInterrupted{ false };

    // Ctrl+C handler: only sets a flag that the main loop polls.
    extern "C" void onInterrupt(int) {
        globalInterrupted = true;
    }

    // LocationSource that never captures: every query fails with NOT_IN_GAME.
    class NotInGameSource final : public chim::LocationSource {
    public:
        // No game is loaded in the probe.
        chim::LoadContext loadContext() override {
            return {};
        }

        // Always fails with NOT_IN_GAME; nothing is invented.
        chim::CaptureOutcome capture(const chim::LoadContext&, std::chrono::milliseconds) override {
            chim::CaptureOutcome outcome;
            outcome.errorCode = "NOT_IN_GAME";
            outcome.errorMessage = "chim_probe is not Skyrim; no location was captured";
            return outcome;
        }
    };

    // DialogueSource that never captures or presents, because the probe is not Skyrim.
    class NotInGameDialogue final : public chim::DialogueSource {
    public:
        // Always fails with NOT_IN_GAME.
        chim::SnapshotOutcome captureTurn(const chim::TurnFences&, std::uint32_t, std::chrono::milliseconds) override {
            chim::SnapshotOutcome outcome;
            outcome.errorCode = "NOT_IN_GAME";
            outcome.errorMessage = "chim_probe is not Skyrim; no NPC was captured";
            return outcome;
        }

        // Always reports not_presented with NOT_IN_GAME.
        chim::PresentOutcome presentTurn(const chim::TurnFences&, std::uint32_t, const chim::ReferenceProvenance&, const std::string&,
            const std::string&, std::chrono::steady_clock::time_point, std::chrono::milliseconds) override {
            chim::PresentOutcome outcome;
            outcome.reason = "NOT_IN_GAME";
            return outcome;
        }
    };
}

// Parses the arguments, starts the same workers as chim.dll with stand-in game sources,
// runs until Ctrl+C or the runtime ends, then stops them and logs how long stopping took.
// With --simulate-actions, the action simulation is installed before any worker starts and
// stopped after the request worker, so the adapter outlives every call into it.
// Exit codes: 0 after a clean run, 1 when the log or a worker cannot start, 2 for invalid arguments.
int main(int argc, char* argv[]) {
    // --ready-context publishes a "ready" context so the server accepts turns
    // for this probe; captures still fail with NOT_IN_GAME.
    bool                     readyContext = false;
    // --simulate-actions <fixture> runs the labelled action simulation (loopback servers only).
    std::string              actionFixture;
    bool                     simulateActions = false;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--ready-context") == 0) {
            readyContext = true;
        } else if (std::strcmp(argv[i], "--simulate-actions") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--simulate-actions needs a fixture file\n");
                return 2;
            }
            simulateActions = true;
            actionFixture = argv[++i];
        } else {
            args.emplace_back(argv[i]);
        }
    }
    if (args.size() < 2 || args.size() > 4) {
        std::fprintf(stderr, "usage: chim_probe <ws://host:port/path> <log-file> [runtime-seconds] [http://api-host:port[/path]] [--ready-context]\n"
                             "                  [--simulate-actions <fixture-file>]\n"
                             "Runs until Ctrl+C, or for runtime-seconds (1-86400; 0 = until Ctrl+C).\n"
                             "The API base defaults to http:// plus the WebSocket URL's host and port. An explicit base may\n"
                             "add a path prefix, e.g. http://host/ChimServer (a trailing /api/v1 is also accepted).\n"
                             "--ready-context publishes a ready game context (captures still answer NOT_IN_GAME).\n"
                             "--simulate-actions (with --ready-context, loopback URLs only) registers the fixture's two NPCs\n"
                             "and reports every claimed action as SIMULATED; nothing is done in a game.\n");
        return 2;
    }

    long runtimeSeconds = 0;
    if (args.size() >= 3) {
        char* end = nullptr;
        runtimeSeconds = std::strtol(args[2].c_str(), &end, 10);
        if (end == args[2].c_str() || *end != '\0' || runtimeSeconds < 0 || runtimeSeconds > 86400) {
            std::fprintf(stderr, "runtime-seconds must be an integer from 0 to 86400\n");
            return 2;
        }
    }
    const auto apiBase = args.size() == 4 ? chim::validateApiBase(args[3]) : chim::apiBaseFromWsUrl(args[0]);
    if (apiBase.empty()) {
        std::fprintf(stderr, "invalid API base; use http://host[:port][/path] (or a ws:// URL to derive it from)\n");
        return 2;
    }
    std::vector<chim::ActionBinding> fixtureBindings;
    if (simulateActions) {
        if (!readyContext) {
            std::fprintf(stderr, "--simulate-actions needs --ready-context\n");
            return 2;
        }
        if (!chim::ActionFixture::isLoopbackBase(apiBase) || !chim::ActionFixture::isLoopbackBase(chim::apiBaseFromWsUrl(args[0]))) {
            std::fprintf(stderr, "--simulate-actions only talks to loopback servers (127.0.0.1, localhost or [::1])\n");
            return 2;
        }
        const auto refused = chim::ActionFixture::load(actionFixture, fixtureBindings);
        if (!refused.empty()) {
            std::fprintf(stderr, "action fixture refused: %s\n", refused.c_str());
            return 2;
        }
    }

    chim::Log log(args[1]);
    if (!log.isOpen()) {
        std::fprintf(stderr, "cannot open log file\n");
        return 1;
    }
    log.write("cli_started", "runtime_s=" + std::to_string(runtimeSeconds) + " api_base=" + chim::escapeControls(apiBase) +
                                 " ready_context=" + (readyContext ? "1" : "0") + " simulate_actions=" + (simulateActions ? "1" : "0"));

    std::signal(SIGINT, onInterrupt);

    chim::GameContext context;
    context.change(readyContext, 0, "probe");
    log.write("game_instance", "game_instance_id=" + context.instanceId());

    // Declared before the request handler, so it is destroyed after it.
    std::unique_ptr<chim::ActionSimulation> simulation;
    NotInGameSource                         source;
    NotInGameDialogue                       dialogue;
    chim::RequestHandler                    requests(apiBase, log, source, context, dialogue);
    chim::ContextPublisher                  publisher(apiBase, log, context);
    chim::NotificationClient                client(args[0], log, "cli_received", &requests);
    if (simulateActions) {
        simulation = std::make_unique<chim::ActionSimulation>(context, log, fixtureBindings, context.snapshot().loadGeneration);
        if (!simulation->start()) {
            std::fprintf(stderr, "could not start the action simulation\n");
            return 1;
        }
        requests.setActions(&simulation->source());
        publisher.setPublishedListener([&requests](const chim::ContextSnapshot& argContext) { requests.onContextPublished(argContext); });
        log.write("cli_actions_simulated", "bindings=" + std::to_string(fixtureBindings.size()) + " outcomes=SIMULATED");
    }
    if (!requests.start() || !publisher.start() || !client.start()) {
        std::fprintf(stderr, "could not start; only plain ws:// URLs are supported\n");
        return 1;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(runtimeSeconds);
    while (!globalInterrupted && (runtimeSeconds == 0 || std::chrono::steady_clock::now() < deadline)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    // Exercises the bounded stop/join paths outside any loader lock: the
    // receive thread first (no new work), then the publisher (no new registrations),
    // then the request worker, and only then the simulated game thread it may wait on.
    const auto stopBegin = std::chrono::steady_clock::now();
    client.stop();
    publisher.stop();
    requests.stop();
    if (simulation) {
        simulation->stop();
    }
    const auto stopMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - stopBegin).count();
    log.write("cli_stopped", std::string("reason=") + (globalInterrupted ? "interrupt" : "runtime") + " stop_ms=" + std::to_string(stopMs));
    return 0;
}
