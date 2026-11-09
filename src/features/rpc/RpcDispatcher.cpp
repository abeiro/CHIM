// Game call dispatching. See RpcDispatcher.h.

#include "features/rpc/RpcDispatcher.h"

#include "core/LoadEpoch.h"
#include "net/ServerSocket.h"
#include "skyrim/ActorCondition.h"

#include <algorithm>
#include <exception>

namespace chim {
    RpcDispatcher& RpcDispatcher::get() {
        // Heap allocated and never deleted: game tasks may still reference it while the process ends.
        static auto* instance = new RpcDispatcher();
        return *instance;
    }

    RpcDispatcher::RpcDispatcher() {
        // "ping" proves the whole path works without touching the game, so it answers on the socket thread.
        add("ping", Thread::Socket, [](const nlohmann::json&) { return RpcOutcome::success({{"pong", true}}); });
    }

    void RpcDispatcher::add(const std::string& argMethod, Thread argThread, Handler argHandler) {
        // Only called while the plugin loads, so there is no reader yet.
        if (methods.contains(argMethod)) {
            spdlog::warn("rpc_method_replaced method={}", argMethod);
        }
        methods[argMethod] = Method{argThread, std::move(argHandler)};
    }

    void RpcDispatcher::onRequest(const nlohmann::json& argMessage) {
        // Everything that can be refused is refused here, on the socket thread, without the game.
        // A request without an id cannot be answered at all, so it is only logged.
        const auto idField = argMessage.find("id");
        if (idField == argMessage.end() || !idField->is_string()) {
            spdlog::warn("rpc_request_ignored reason=missing_id");
            return;
        }
        const auto id = idField->get<std::string>();
        const auto method = argMessage.value("method", nlohmann::json()).is_string() ? argMessage["method"].get<std::string>() : std::string();

        const auto found = methods.find(method);
        if (found == methods.end()) {
            respond(id, method, RpcOutcome::failure("unknown_method", "The plugin has no method named '" + method + "'."));
            return;
        }
        const auto paramsField = argMessage.find("params");
        const auto params = paramsField == argMessage.end() || paramsField->is_null() ? nlohmann::json::object() : *paramsField;
        if (!params.is_object()) {
            respond(id, method, RpcOutcome::failure("bad_params", "params must be a JSON object."));
            return;
        }
        const auto timeoutField = argMessage.find("timeout_ms");
        const int  timeoutMs = timeoutField != argMessage.end() && timeoutField->is_number_integer()
                                   ? std::clamp(timeoutField->get<int>(), 1, MAX_TIMEOUT_MS)
                                   : DEFAULT_TIMEOUT_MS;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

        if (found->second.thread == Thread::Socket) {
            respond(id, method, invoke(found->second.handler, params));
            return;
        }

        if (found->second.thread == Thread::InputPoll) {
            const auto connection = ServerSocket::get().connectionEpoch();
            const auto socketId = ServerSocket::get().clientId();
            const auto epoch = LoadEpoch::ready();
            if (socketId.empty() || !epoch) {
                respond(id, method, RpcOutcome::failure("not_in_game", "No ready game connection."), connection);
                return;
            }
            const bool typed = params.value("input_mode", nlohmann::json()) == "standard";
            bool accepted = false;
            {
                std::lock_guard lock(inputMutex);
                if (!inputWork || std::chrono::steady_clock::now() >= inputDeadline) {
                    inputDeadline = deadline;
                    inputIsTyped = typed;
                    inputWork = [id, method, params, handler = found->second.handler, deadline, socketId, epoch, connection] {
                        const auto current = [&] {
                            return ServerSocket::get().connectionEpoch() == connection &&
                                std::chrono::steady_clock::now() < deadline && LoadEpoch::isReady(epoch) &&
                                ServerSocket::get().clientId() == socketId;
                        };
                        if (!current()) {
                            return;
                        }
                        auto* ui = RE::UI::GetSingleton();
                        auto outcome = ui && !ui->IsMenuOpen(RE::Console::MENU_NAME) && isGameReady() ? invoke(handler, params) :
                            RpcOutcome::failure("not_in_game", "No game is loaded.");
                        if (current()) {
                            respond(id, method, outcome, connection);
                        }
                    };
                    inputPending.store(true);
                    accepted = true;
                }
            }
            if (accepted && typed) {
                wakeOptionalRead();
            } else if (!accepted) {
                respond(id, method, RpcOutcome::failure("busy", "An optional game read is waiting."), connection);
            }
            return;
        }

        // Game calls take an in-flight slot until the game thread has handled them.
        if (inFlight.fetch_add(1) >= MAX_IN_FLIGHT) {
            inFlight.fetch_sub(1);
            respond(id, method, RpcOutcome::failure("busy", "Too many game calls are waiting."));
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            inFlight.fetch_sub(1);
            respond(id, method, RpcOutcome::failure("not_in_game", "The game task interface is not available."));
            return;
        }
        // The game confirmed when the call arrived; a call that waits across a load is refused.
        const Handler handler = found->second.handler;
        const auto    originEpoch = LoadEpoch::ready();
        try {
            tasks->AddTask([this, id, method, handler, params, deadline, originEpoch]() { runGameCall(id, method, handler, params, deadline, originEpoch); });
        } catch (const std::exception& argError) {
            inFlight.fetch_sub(1);
            spdlog::error("rpc_task_failed id={} method={} error={}", id, method, argError.what());
            respond(id, method, RpcOutcome::failure("internal_error", "The call could not be queued for the game."));
        }
    }

    void RpcDispatcher::onInputPoll() {
        // Do not lock or touch engine state on the ordinary empty poll.
        if (!inputPending.load() || !ActorCondition::onMainThread()) {
            return;
        }
        drainOptionalRead();
    }

    void RpcDispatcher::wakeOptionalRead() {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return;
        }
        {
            std::lock_guard lock(inputMutex);
            if (!inputWork || !inputIsTyped || wakeQueued) {
                return;
            }
            wakeQueued = true;
        }
        try {
            // The regular SKSE task queue can run on a worker in active gameplay.
            tasks->AddUITask([this] {
                {
                    std::lock_guard lock(inputMutex);
                    wakeQueued = false;
                }
                if (!inputPending.load()) {
                    return;
                }
                if (!ActorCondition::onMainThread()) {
                    spdlog::warn("rpc_optional_task_skipped reason=off_main_thread");
                    return;
                }
                // The chat closes when it queues the line. Give the typed turn a wake while
                // gameplay resumes, even though no new input event may arrive.
                auto* ui = RE::UI::GetSingleton();
                if (!ui || ui->GameIsPaused()) {
                    spdlog::info("rpc_optional_task_skipped reason=game_paused");
                    return;
                }
                drainOptionalRead(true);
            });
        } catch (const std::exception& argError) {
            std::lock_guard lock(inputMutex);
            wakeQueued = false;
            spdlog::warn("rpc_optional_task_failed error={}", argError.what());
        }
    }

    void RpcDispatcher::drainOptionalRead(bool argFromWake) {
        std::function<void()> work;
        {
            std::lock_guard lock(inputMutex);
            if (argFromWake && !inputIsTyped) {
                return;
            }
            if (std::chrono::steady_clock::now() < inputDeadline) {
                work.swap(inputWork);
            } else {
                inputWork = {};
            }
            inputPending.store(false);
        }
        if (work) {
            auto* ui = RE::UI::GetSingleton();
            spdlog::info("rpc_optional_dispatch source={} main_thread={} paused={}", argFromWake ? "ui_task" : "input_poll",
                RE::Main::GetSingleton()->threadID, ui && ui->GameIsPaused());
            work();
        }
    }


    void RpcDispatcher::runGameCall(const std::string& argId, const std::string& argMethod, const Handler& argHandler, const nlohmann::json& argParams,
        std::chrono::steady_clock::time_point argDeadline, std::uint64_t argOriginEpoch) {
        // A call whose time ran out is skipped: the server has already answered its caller with a
        // timeout, so reading the game would only cost a frame.
        struct InFlightRelease {
            std::atomic<std::size_t>& counter;
            ~InFlightRelease() { counter.fetch_sub(1); }
        } release{inFlight};

        if (std::chrono::steady_clock::now() > argDeadline) {
            spdlog::warn("rpc_call_skipped id={} method={} reason=deadline_passed", argId, argMethod);
            return;
        }
        if (!LoadEpoch::isReady(argOriginEpoch)) {
            respond(argId, argMethod, RpcOutcome::failure("not_in_game", "The game changed before the call ran."));
            return;
        }
        if (!isGameReady()) {
            respond(argId, argMethod, RpcOutcome::failure("not_in_game", "No game is loaded."));
            return;
        }
        respond(argId, argMethod, invoke(argHandler, argParams));
    }

    bool RpcDispatcher::isGameReady() {
        // Before a save loads, and during a loading screen, actors cannot be read reliably.
        auto* ui = RE::UI::GetSingleton();
        return RE::PlayerCharacter::GetSingleton() && ui && !ui->IsMenuOpen(RE::MainMenu::MENU_NAME) && !ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
    }

    RpcOutcome RpcDispatcher::invoke(const Handler& argHandler, const nlohmann::json& argParams) {
        // A handler bug must cost one call, not the thread it runs on.
        try {
            return argHandler(argParams);
        } catch (const std::exception& argError) {
            spdlog::error("rpc_handler_failed error={}", argError.what());
            return RpcOutcome::failure("internal_error", argError.what());
        }
    }

    void RpcDispatcher::respond(const std::string& argId, const std::string& argMethod, const RpcOutcome& argOutcome,
        std::uint64_t argConnectionEpoch) {
        // ServerSocket only queues the message, so this is cheap on the game thread too.
        nlohmann::json message = {{"type", RESPONSE_TYPE}, {"id", argId}, {"ok", argOutcome.ok}};
        if (argOutcome.ok) {
            message["result"] = argOutcome.result;
            spdlog::info("rpc_answered id={} method={}", argId, argMethod);
        } else {
            message["error"] = {{"code", argOutcome.errorCode}, {"message", argOutcome.errorMessage}};
            spdlog::warn("rpc_failed id={} method={} code={}", argId, argMethod, argOutcome.errorCode);
        }
        ServerSocket::get().send(std::move(message), argConnectionEpoch);
    }
}
