// chim_probe's labelled action simulation (see ActionSimulation.h). Not part of chim.dll.

#include "features/actions/ActionSimulation.h"

#include <algorithm>
#include <fstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace chim {
    namespace {
        // Parses 1 to argMaxDigits hex digits; false for anything else.
        bool parseHex(std::string_view argText, std::size_t argMaxDigits, std::uint32_t& argOut) {
            if (argText.empty() || argText.size() > argMaxDigits) {
                return false;
            }
            std::uint32_t value = 0;
            for (const char c : argText) {
                int digit = 0;
                if (c >= '0' && c <= '9') {
                    digit = c - '0';
                } else if (c >= 'A' && c <= 'F') {
                    digit = c - 'A' + 10;
                } else if (c >= 'a' && c <= 'f') {
                    digit = c - 'a' + 10;
                } else {
                    return false;
                }
                value = value * 16 + static_cast<std::uint32_t>(digit);
            }
            argOut = value;
            return true;
        }
    }

    // The whole file is read at once within MAX_FILE_BYTES. Each line needs all three fields;
    // the protocol's registration rules check the values again before anything is sent.
    std::string ActionFixture::load(const std::string& argPath, std::vector<ActionBinding>& argOut) {
        std::ifstream file(argPath, std::ios::binary);
        if (!file) {
            return "cannot_open";
        }
        std::string text(MAX_FILE_BYTES + 1, '\0');
        file.read(text.data(), static_cast<std::streamsize>(text.size()));
        if (file.bad()) {
            return "cannot_read";
        }
        text.resize(static_cast<std::size_t>(file.gcount()));
        if (text.size() > MAX_FILE_BYTES) {
            return "too_large";
        }
        std::vector<ActionBinding> bindings;
        std::size_t                begin = 0;
        while (begin < text.size()) {
            auto end = text.find('\n', begin);
            if (end == std::string::npos) {
                end = text.size();
            }
            std::string_view line(text.data() + begin, end - begin);
            begin = end + 1;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
                line.remove_suffix(1);
            }
            if (line.empty() || line.front() == '#') {
                continue;
            }
            const auto first = line.find(' ');
            const auto second = first == std::string_view::npos ? first : line.find(' ', first + 1);
            if (second == std::string_view::npos || second + 1 >= line.size()) {
                return "malformed_line";
            }
            ActionBinding binding;
            if (line.substr(0, first).size() != 8 || !parseHex(line.substr(0, first), 8, binding.rid) ||
                !parseHex(line.substr(first + 1, second - first - 1), 6, binding.localFormId)) {
                return "malformed_line";
            }
            binding.plugin = std::string(line.substr(second + 1));
            const auto sameRid = [&binding](const ActionBinding& argOther) { return argOther.rid == binding.rid; };
            if (std::any_of(bindings.begin(), bindings.end(), sameRid)) {
                return "repeated_rid";
            }
            if (bindings.size() >= BINDING_COUNT) {
                return "too_many_bindings";
            }
            bindings.push_back(std::move(binding));
        }
        if (bindings.size() != BINDING_COUNT) {
            return "too_few_bindings";
        }
        argOut = std::move(bindings);
        return {};
    }

    // Only the host is compared; the port is free. A name other than localhost is refused even
    // if it would resolve to this machine.
    bool ActionFixture::isLoopbackBase(const std::string& argHttpBase) {
        constexpr std::string_view scheme = "http://";
        if (argHttpBase.compare(0, scheme.size(), scheme) != 0) {
            return false;
        }
        const std::string_view rest = std::string_view(argHttpBase).substr(scheme.size());
        const std::string_view authority = rest.substr(0, rest.find('/'));
        std::string_view       host;
        if (!authority.empty() && authority.front() == '[') {
            const auto close = authority.find(']');
            host = close == std::string_view::npos ? authority : authority.substr(0, close + 1);
        } else {
            host = authority.substr(0, authority.find_first_of(":/")); // a base may carry a path prefix
        }
        return host == "127.0.0.1" || host == "localhost" || host == "[::1]";
    }

    // Joining here keeps a running task from outliving the world it reads.
    SimulatedGameThread::~SimulatedGameThread() {
        stop();
    }

    // A thread that cannot be created leaves the simulation off.
    bool SimulatedGameThread::start() {
        if (memberThread.joinable()) {
            return true;
        }
        try {
            memberThread = std::thread([this]() { run(); });
        } catch (const std::system_error&) {
            return false;
        }
        return true;
    }

    // Wakes the thread and waits for it; the queue is drained before it ends.
    void SimulatedGameThread::stop() {
        {
            std::lock_guard lock(memberMutex);
            memberStopping = true;
        }
        memberCv.notify_all();
        if (memberThread.joinable()) {
            memberThread.join();
        }
    }

    // Refuses after stop() and when MAX_QUEUED tasks are waiting.
    bool SimulatedGameThread::schedule(std::function<void()> argTask) {
        {
            std::lock_guard lock(memberMutex);
            if (memberStopping || memberTasks.size() >= MAX_QUEUED) {
                return false;
            }
            memberTasks.push_back(std::move(argTask));
        }
        memberCv.notify_one();
        return true;
    }

    // Tasks run without the lock held. Dispatcher tasks never throw; anything else is a bug in
    // the probe, so it is left to end the process.
    void SimulatedGameThread::run() {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock lock(memberMutex);
                memberCv.wait(lock, [this]() { return memberStopping || !memberTasks.empty(); });
                if (memberTasks.empty()) {
                    return;
                }
                task = std::move(memberTasks.front());
                memberTasks.pop_front();
            }
            task();
        }
    }

    // The fixture has already been checked by ActionFixture::load().
    SimulatedActionWorld::SimulatedActionWorld(std::vector<ActionBinding> argBindings, std::uint32_t argLoadGeneration, Log& argLog) :
        memberBindings(std::move(argBindings)), memberLoadGeneration(argLoadGeneration), memberLog(argLog) {}

    // Both catalogue capabilities, so the probe can exercise either type.
    std::vector<std::string> SimulatedActionWorld::capabilities() const {
        return { ActionProtocol::capabilityName(ActionType::FOLLOW), ActionProtocol::capabilityName(ActionType::LOOK_AT) };
    }

    // The probe never changes its load.
    bool SimulatedActionWorld::loadCurrent(std::uint32_t argLoadGeneration) {
        return argLoadGeneration == memberLoadGeneration;
    }

    // Exactly the fixture.
    std::vector<ActionBinding> SimulatedActionWorld::knownBindings() {
        return memberBindings;
    }

    // Every fixture NPC counts as loaded with its fixture provenance; any other rid is not loaded.
    const char* SimulatedActionWorld::loadedActor(std::uint32_t argRid, ActionBinding& argOut) {
        for (const auto& binding : memberBindings) {
            if (binding.rid == argRid) {
                argOut = binding;
                return nullptr;
            }
        }
        return "NOT_IN_FIXTURE";
    }

    // Nothing is performed. The log line and the result message both say SIMULATED, so a
    // reader of either cannot take it for a game outcome.
    ActionExecution SimulatedActionWorld::perform(const ActionCommand& argCommand) {
        const std::string type = ActionProtocol::typeName(argCommand.request.type);
        memberLog.write("action_simulated", "action_id=" + argCommand.actionId + " action_type=" + type + " outcome=completed");
        return { ExecutionStatus::COMPLETED, {}, "SIMULATED by chim_probe: " + type + " was not performed in a game" };
    }

    // The dispatcher queues through the simulated game thread and reports no failures of its own.
    ActionSimulation::ActionSimulation(GameContext& argContext, Log& argLog, std::vector<ActionBinding> argBindings, std::uint32_t argLoadGeneration) :
        memberWorld(std::move(argBindings), argLoadGeneration, argLog),
        memberTasks([this](std::function<void()> argTask) { return memberGameThread.schedule(std::move(argTask)); }, nullptr, TASK_GRACE),
        memberBridge(memberTasks, argContext, memberWorld) {}
}
