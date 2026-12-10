// ExtensionActions implementation. The script is called with DispatchStaticCall on the game thread; a timer thread
// expires requests on real time, also while the game is paused. Each request is reported exactly once: by complete(),
// by the timer or by a load.

#include "features/extensions/ExtensionActions.h"

#include "core/LoadEpoch.h"
#include "features/references/ReferenceResolver.h"
#include "features/rpc/RpcDispatcher.h"
#include "net/ApiClient.h"

#include <algorithm>
#include <cmath>
#include <regex>

namespace chim {
    namespace {
        // The form a {"rid": "<8 hex>"} reference names, or nothing when the reference is malformed.
        std::optional<RE::FormID> formOf(const nlohmann::json& argReference) {
            const auto rid = argReference.is_object() ? argReference.value("rid", nlohmann::json()) : nlohmann::json();
            return rid.is_string() ? ReferenceResolver::parseRid(rid.get<std::string>()) : std::nullopt;
        }

        // A string field of argParams that matches argPattern, or nothing.
        std::optional<std::string> textField(const nlohmann::json& argParams, const char* argName, const std::regex& argPattern) {
            const auto value = argParams.value(argName, nlohmann::json());
            if (!value.is_string() || !std::regex_match(value.get_ref<const std::string&>(), argPattern)) {
                return std::nullopt;
            }
            return value.get<std::string>();
        }
    }

    ExtensionActions& ExtensionActions::get() {
        // Heap allocated and never deleted, so no destructor joins the timer at process exit.
        static auto* instance = []() {
            auto* actions = new ExtensionActions();
            actions->timer = std::jthread([actions](std::stop_token argStop) { actions->runTimer(argStop); });
            return actions;
        }();
        return *instance;
    }

    RpcOutcome ExtensionActions::dispatch(const nlohmann::json& argParams) {
        // Params: extension, request_id, action, script, actor, target (or null), value, arguments.
        static const std::regex EXTENSION_ID(R"(^[a-z][a-z0-9]*(-[a-z0-9]+)*$)");
        static const std::regex REQUEST_ID(R"(^[A-Za-z0-9._:-]{1,64}$)");
        static const std::regex ACTION_NAME(R"(^[A-Za-z][A-Za-z0-9_]{0,63}$)");
        static const std::regex SCRIPT_NAME(R"(^[A-Za-z_][A-Za-z0-9_]{0,127}$)");
        const auto extension = textField(argParams, "extension", EXTENSION_ID);
        const auto requestId = textField(argParams, "request_id", REQUEST_ID);
        const auto action = textField(argParams, "action", ACTION_NAME);
        const auto script = textField(argParams, "script", SCRIPT_NAME);
        if (!extension || !requestId || !action || !script) {
            return RpcOutcome::failure("bad_params", "extension, request_id, action and script are required and must be well formed.");
        }
        const auto valueField = argParams.value("value", nlohmann::json(0.0));
        const auto arguments = argParams.value("arguments", nlohmann::json::object());
        if (!valueField.is_number() || !std::isfinite(valueField.get<double>()) || !arguments.is_object()) {
            return RpcOutcome::failure("bad_params", "value must be a finite number and arguments an object.");
        }
        const auto actorForm = formOf(argParams.value("actor", nlohmann::json()));
        if (!actorForm) {
            return RpcOutcome::failure("bad_params", "actor must be {\"rid\"}.");
        }
        auto* actor = RE::TESForm::LookupByID<RE::Actor>(*actorForm);
        if (!actor) {
            return RpcOutcome::failure("actor_not_found", "No actor matches the reference.");
        }
        RE::TESObjectREFR* target = nullptr;
        const auto targetField = argParams.value("target", nlohmann::json());
        if (!targetField.is_null()) {
            const auto targetForm = formOf(targetField);
            if (!targetForm) {
                return RpcOutcome::failure("bad_params", "target must be {\"rid\"} or null.");
            }
            target = RE::TESForm::LookupByID<RE::TESObjectREFR>(*targetForm);
            if (!target) {
                return RpcOutcome::failure("target_not_found", "No reference matches the target.");
            }
        }
        const auto epoch = LoadEpoch::ready();
        if (!LoadEpoch::isReady(epoch)) {
            return RpcOutcome::failure("not_ready", "No game is loaded.");
        }
        {
            std::lock_guard lock(mutex);
            if (std::any_of(open.begin(), open.end(), [&](const Request& argRequest) { return argRequest.requestId == *requestId; })) {
                return RpcOutcome::failure("duplicate_request", "This request is already open.");
            }
            if (open.size() >= MAX_OPEN) {
                return RpcOutcome::failure("busy", "Too many extension actions are waiting for their script.");
            }
        }

        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return RpcOutcome::failure("not_ready", "The Papyrus virtual machine is not available.");
        }
        // MakeFunctionArguments takes its values by move: requestId, action, actor, target, value, argsJson.
        std::string idArgument = *requestId;
        std::string actionArgument = *action;
        RE::Actor*  actorArgument = actor;
        RE::TESObjectREFR* targetArgument = target;
        float       value = static_cast<float>(valueField.get<double>());
        std::string argsJson = arguments.dump();
        auto* args = RE::MakeFunctionArguments(std::move(idArgument), std::move(actionArgument), std::move(actorArgument), std::move(targetArgument),
            std::move(value), std::move(argsJson));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> noResult;
        if (!vm->DispatchStaticCall(RE::BSFixedString(script->c_str()), RE::BSFixedString(HANDLER_FUNCTION), args, noResult)) {
            spdlog::warn("extension_action_refused request_id={} extension={} action={} script={} reason=script_call_failed", *requestId, *extension,
                *action, *script);
            return RpcOutcome::failure("script_unavailable", "The script or its global OnChimAction function is missing.");
        }
        {
            std::lock_guard lock(mutex);
            open.push_back({*requestId, *extension, *action, epoch, std::chrono::steady_clock::now() + ANSWER_TIME});
        }
        wakeUp.notify_all();
        spdlog::info("extension_action_dispatched request_id={} extension={} action={} script={} actor={:08X}", *requestId, *extension, *action,
            *script, actor->GetFormID());
        return RpcOutcome::success({{"dispatched", true}});
    }

    bool ExtensionActions::complete(const std::string& argRequestId, const std::string& argStatus, const std::string& argDetail) {
        // The first call for an open request wins; a replay or an unknown id is refused.
        if (argStatus != "succeeded" && argStatus != "failed" && argStatus != "skipped" && argStatus != "unknown") {
            spdlog::warn("extension_action_completion_refused request_id={} reason=status", argRequestId.substr(0, MAX_REQUEST_ID_BYTES));
            return false;
        }
        if (argDetail.size() > MAX_DETAIL_BYTES) {
            spdlog::warn("extension_action_completion_refused request_id={} reason=detail_size", argRequestId.substr(0, MAX_REQUEST_ID_BYTES));
            return false;
        }
        Request request;
        {
            std::lock_guard lock(mutex);
            const auto found = std::find_if(open.begin(), open.end(), [&](const Request& argRequest) { return argRequest.requestId == argRequestId; });
            if (found == open.end() || !LoadEpoch::isReady(found->epoch) || std::chrono::steady_clock::now() >= found->deadline) {
                spdlog::info("extension_action_completion_refused request_id={} reason=not_open", argRequestId.substr(0, MAX_REQUEST_ID_BYTES));
                return false;
            }
            request = std::move(*found);
            open.erase(found);
        }
        postResult(request, argStatus, argDetail);
        return true;
    }

    void ExtensionActions::onGameEnding() {
        // Each open request is answered once, as expired: the script of the old load will never answer.
        std::vector<Request> ended;
        {
            std::lock_guard lock(mutex);
            ended.swap(open);
        }
        for (const auto& request : ended) {
            postResult(request, "expired", "load");
        }
    }

    void ExtensionActions::runTimer(std::stop_token argStop) {
        // Sleeps until the earliest deadline, then reports every request past it.
        std::unique_lock lock(mutex);
        while (!argStop.stop_requested()) {
            if (open.empty()) {
                wakeUp.wait(lock, argStop, [this]() { return !open.empty(); });
                continue;
            }
            const auto earliest = std::min_element(open.begin(), open.end(), [](const Request& argLeft, const Request& argRight) {
                return argLeft.deadline < argRight.deadline;
            })->deadline;
            wakeUp.wait_until(lock, argStop, earliest, [this, earliest]() {
                return std::any_of(open.begin(), open.end(), [earliest](const Request& argRequest) { return argRequest.deadline < earliest; });
            });
            const auto now = std::chrono::steady_clock::now();
            std::vector<Request> expired;
            for (auto request = open.begin(); request != open.end();) {
                if (request->deadline <= now) {
                    expired.push_back(std::move(*request));
                    request = open.erase(request);
                } else {
                    ++request;
                }
            }
            lock.unlock();
            for (const auto& request : expired) {
                postResult(request, "expired", "");
            }
            lock.lock();
        }
    }

    void ExtensionActions::postResult(const Request& argRequest, const std::string& argStatus, const std::string& argDetail) {
        // Sent outside the load fence: an action that expired because of a load is still reported to the server.
        nlohmann::json body = {{"type", "extensions.action_result"}, {"request_id", argRequest.requestId}, {"extension", argRequest.extension},
            {"action", argRequest.action}, {"status", argStatus}, {"detail", argDetail}};
        spdlog::info("extension_action_completed request_id={} extension={} action={} status={}", argRequest.requestId, argRequest.extension,
            argRequest.action, argStatus);
        const bool queued = ApiClient::get().post(RESULT_PATH, std::move(body), [requestId = argRequest.requestId](const ApiResponse& argResponse) {
            if (argResponse.status != 200) {
                spdlog::warn("extension_action_result_failed request_id={} status={} error={}", requestId, argResponse.status, argResponse.error);
            }
        });
        if (!queued) {
            spdlog::warn("extension_action_result_not_queued request_id={}", argRequest.requestId);
        }
    }
}
