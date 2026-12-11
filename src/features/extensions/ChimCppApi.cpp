// ChimCppApi implementation. Table entries run on the caller's thread: they copy their arguments and call the CHIM_API
// natives that may already run on any Papyrus thread, so the thread rules stay those of the natives. Actor pointers are
// read only for their form ID on the caller's thread and looked up again on the game thread by the code they reach.

#include "features/extensions/ChimCppApi.h"

#include "core/LoadEpoch.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/extensions/ExtensionApi.h"
#include "net/ApiClient.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/GameTask.h"
#include "skyrim/Papyrus.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <regex>

namespace chim {
    namespace {
        // A C string from another plugin as a string; nullptr is "".
        std::string textOf(const char* argText) {
            return argText ? std::string(argText) : std::string();
        }

        // Writes argValue NUL-terminated into argBuffer, cut to fit, and returns its full length.
        std::size_t copyOut(const std::string& argValue, char* argBuffer, std::size_t argBufferSize) {
            if (argBuffer && argBufferSize > 0) {
                const auto copied = std::min(argValue.size(), argBufferSize - 1);
                std::memcpy(argBuffer, argValue.data(), copied);
                argBuffer[copied] = '\0';
            }
            return argValue.size();
        }
    }

    ChimCppApi& ChimCppApi::get() {
        // Heap allocated and never deleted: other plugins keep the table pointer until the process exits.
        static auto* instance = new ChimCppApi();
        return *instance;
    }

    ChimCppApi::ChimCppApi() {
        // Fields are filled in the order of CHIM_API.h; size and level tell readers what this build has.
        table.size = static_cast<std::uint32_t>(sizeof(ChimApi::ChimApiV1));
        table.level = static_cast<std::uint32_t>(ExtensionApi::API_LEVEL);
        table.sendContextEvent = &ChimCppApi::sendContextEvent;
        table.requestComment = &ChimCppApi::requestComment;
        table.setMouthBusy = &ChimCppApi::setMouthBusy;
        table.setActorState = &ChimCppApi::setActorState;
        table.extensionStatus = &ChimCppApi::extensionStatus;
        table.extensionSetting = &ChimCppApi::extensionSetting;
        table.addPushListener = &ChimCppApi::addPushListener;
        table.removePushListener = &ChimCppApi::removePushListener;
        table.isMouthBusy = &ChimCppApi::isMouthBusy;
        table.beginOverride = &ChimCppApi::beginOverride;
        table.endOverride = &ChimCppApi::endOverride;
        table.releaseActor = &ChimCppApi::releaseActor;
        table.resumeActor = &ChimCppApi::resumeActor;
        table.confirm = &ChimCppApi::confirm;
        table.extensionVersion = &ChimCppApi::extensionVersion;
        table.isExtensionEnabled = &ChimCppApi::isExtensionEnabled;
        table.clearActorState = &ChimCppApi::clearActorState;
        table.completeRequest = &ChimCppApi::completeRequest;
        table.hostilesNearPlayer = &ChimCppApi::hostilesNearPlayer;
        table.isInputCaptured = &ChimCppApi::isInputCaptured;
        table.requestCommentEx = &ChimCppApi::requestCommentEx;
        table.callRoute = &ChimCppApi::callRoute;
    }

    void ChimCppApi::announce() {
        // Receiver nullptr: every plugin that registered a listener for sender "CHIM" at kPostLoad gets the message.
        if (announced) {
            return;
        }
        announced = true;
        const auto* messaging = SKSE::GetMessagingInterface();
        if (!messaging) {
            spdlog::warn("chim_cpp_api_not_sent reason=no_messaging_interface");
            return;
        }
        const bool sent = messaging->Dispatch(ChimApi::MESSAGE_INTERFACE, &table, static_cast<std::uint32_t>(sizeof(table)), nullptr);
        spdlog::info("chim_cpp_api_sent level={} size={} dispatched={}", table.level, table.size, sent);
    }

    bool ChimCppApi::hasListener(const std::string& argExtensionId) {
        std::lock_guard lock(mutex);
        return std::any_of(listeners.begin(), listeners.end(), [&argExtensionId](const Listener& argListener) {
            return argListener.extensionId == argExtensionId;
        });
    }

    void ChimCppApi::deliver(const std::string& argExtensionId, ChimApi::PushKind argKind, const std::string& argName, const std::string& argJson) {
        // The listeners are copied first, so a callback may add or remove listeners without a deadlock.
        std::vector<Listener> matching;
        {
            std::lock_guard lock(mutex);
            for (const auto& listener : listeners) {
                if (listener.extensionId == argExtensionId) {
                    matching.push_back(listener);
                }
            }
        }
        for (const auto& listener : matching) {
            try {
                listener.callback(argKind, argName.c_str(), argJson.c_str(), listener.context);
            } catch (...) {
                spdlog::error("chim_cpp_api_listener_failed extension={} handle={} name={}", argExtensionId, listener.handle, argName);
            }
        }
    }

    bool ChimCppApi::reserveCall() {
        // Counts calls between the caller and their game task; a full count refuses the call.
        if (queuedCalls.fetch_add(1) >= MAX_QUEUED_CALLS) {
            queuedCalls.fetch_sub(1);
            return false;
        }
        return true;
    }

    void ChimCppApi::finishCall(bool argQueued) {
        // Game tasks run in the order they were added, so this release runs right after the call's own task.
        if (!argQueued || !SKSE::GetTaskInterface()) {
            queuedCalls.fetch_sub(1);
            return;
        }
        GameTask::add(SKSE::GetTaskInterface(), []() { get().queuedCalls.fetch_sub(1); });
    }

    bool ChimCppApi::sendContextEvent(const char* argEventType, RE::Actor* const* argActors, const char* const* argRoles, std::uint32_t argCount,
        const char* argPayloadJson) {
        // The native checks the event, roles and payload; only the arrays are checked here before they are copied.
        if (argCount > Papyrus::MAX_EVENT_ACTORS || (argCount > 0 && (!argActors || !argRoles))) {
            spdlog::warn("chim_cpp_api_refused call=sendContextEvent reason=actors count={}", argCount);
            return false;
        }
        std::vector<RE::Actor*>  actors(argActors, argActors + argCount);
        std::vector<std::string> roles;
        roles.reserve(argCount);
        for (std::uint32_t index = 0; index < argCount; ++index) {
            roles.push_back(textOf(argRoles[index]));
        }
        auto& self = get();
        if (!self.reserveCall()) {
            spdlog::warn("chim_cpp_api_refused call=sendContextEvent reason=queue_full");
            return false;
        }
        const bool queued = Papyrus::sendContextEvent(nullptr, textOf(argEventType), std::move(actors), std::move(roles), textOf(argPayloadJson));
        self.finishCall(queued);
        return queued;
    }

    bool ChimCppApi::requestComment(RE::Actor* argSpeaker, const char* argEventType, const char* argDetailsJson) {
        // Same bounded queue as context events; the native checks the rest.
        auto& self = get();
        if (!self.reserveCall()) {
            spdlog::warn("chim_cpp_api_refused call=requestComment reason=queue_full");
            return false;
        }
        const bool queued = Papyrus::requestComment(nullptr, argSpeaker, textOf(argEventType), textOf(argDetailsJson));
        self.finishCall(queued);
        return queued;
    }

    bool ChimCppApi::setMouthBusy(RE::Actor* argActor, bool argBusy) {
        // The native returns nothing; only a missing actor is refused.
        if (!argActor) {
            return false;
        }
        Papyrus::setMouthBusy(nullptr, argActor, argBusy);
        return true;
    }

    bool ChimCppApi::setActorState(RE::Actor* argActor, const char* argKey, const char* argText, std::uint32_t argTtlSeconds) {
        // An empty text clears the key; a TTL above the native's range stays out of range instead of wrapping.
        if (!argText || argText[0] == '\0') {
            return clearActorState(argActor, argKey);
        }
        const auto ttl = static_cast<std::int32_t>(std::min<std::uint32_t>(argTtlSeconds, ExtensionApi::MAX_ACTOR_STATE_TTL_SECONDS + 1));
        return ExtensionApi::setActorState(nullptr, argActor, textOf(argKey), textOf(argText), ttl);
    }

    int ChimCppApi::extensionStatus(const char* argId) {
        return ExtensionApi::getExtensionStatus(nullptr, textOf(argId));
    }

    std::size_t ChimCppApi::extensionSetting(const char* argId, const char* argKey, char* argBuffer, std::size_t argBufferSize) {
        return copyOut(ExtensionApi::getExtensionSetting(nullptr, textOf(argId), textOf(argKey)), argBuffer, argBufferSize);
    }

    std::uint64_t ChimCppApi::addPushListener(const char* argExtensionId, ChimApi::PushCallback argCallback, void* argContext) {
        // The id is an extension id as manifest.md defines it; pushes name extensions in that form.
        static const std::regex EXTENSION_ID(R"(^[a-z][a-z0-9]*(-[a-z0-9]+)*$)");
        const auto id = textOf(argExtensionId);
        if (!argCallback || id.size() > 64 || !std::regex_match(id, EXTENSION_ID)) {
            spdlog::warn("chim_cpp_api_refused call=addPushListener reason=arguments extension={}", id.substr(0, 64));
            return 0;
        }
        auto&           self = get();
        std::lock_guard lock(self.mutex);
        if (self.listeners.size() >= MAX_LISTENERS) {
            spdlog::warn("chim_cpp_api_refused call=addPushListener reason=full extension={}", id);
            return 0;
        }
        const auto handle = self.nextHandle++;
        self.listeners.push_back(Listener{handle, id, argCallback, argContext});
        spdlog::info("chim_cpp_api_listener_added extension={} handle={}", id, handle);
        return handle;
    }

    void ChimCppApi::removePushListener(std::uint64_t argHandle) {
        auto&           self = get();
        std::lock_guard lock(self.mutex);
        std::erase_if(self.listeners, [argHandle](const Listener& argListener) { return argListener.handle == argHandle; });
    }

    bool ChimCppApi::isMouthBusy(RE::Actor* argActor) {
        return Papyrus::isMouthBusy(nullptr, argActor);
    }

    bool ChimCppApi::beginOverride(RE::Actor* argActor, const char* argKey, const char* argValue, const char* argScopeId) {
        return ExtensionApi::beginOverride(nullptr, argActor, textOf(argKey), textOf(argValue), textOf(argScopeId));
    }

    bool ChimCppApi::endOverride(const char* argScopeId) {
        return ExtensionApi::endOverride(nullptr, textOf(argScopeId));
    }

    bool ChimCppApi::releaseActor(RE::Actor* argActor, const char* argScopeId) {
        return ExtensionApi::releaseActor(nullptr, argActor, textOf(argScopeId));
    }

    bool ChimCppApi::resumeActor(const char* argScopeId) {
        return ExtensionApi::resumeActor(nullptr, textOf(argScopeId));
    }

    bool ChimCppApi::confirm(RE::Actor* argActor, const char* argText, const char* argToken, ChimApi::ConfirmCallback argCallback, void* argContext) {
        // Without a callback the answer is the CHIM_Confirmed mod event, as for Papyrus.
        std::function<void(int)> done;
        if (argCallback) {
            done = [argCallback, argContext](int argAnswer) { argCallback(argAnswer, argContext); };
        }
        return ExtensionApi::get().confirmQuestion(argActor, textOf(argText), textOf(argToken), std::move(done));
    }

    std::size_t ChimCppApi::extensionVersion(const char* argId, char* argBuffer, std::size_t argBufferSize) {
        return copyOut(ExtensionApi::getExtensionVersion(nullptr, textOf(argId)), argBuffer, argBufferSize);
    }

    bool ChimCppApi::isExtensionEnabled(const char* argId, const char* argMinVersion) {
        return ExtensionApi::isExtensionEnabled(nullptr, textOf(argId), textOf(argMinVersion));
    }

    bool ChimCppApi::clearActorState(RE::Actor* argActor, const char* argKey) {
        return ExtensionApi::clearActorState(nullptr, argActor, textOf(argKey));
    }

    bool ChimCppApi::completeRequest(const char* argRequestId, const char* argStatus, const char* argDetail) {
        return ExtensionApi::completeRequest(nullptr, textOf(argRequestId), textOf(argStatus), textOf(argDetail));
    }

    int ChimCppApi::hostilesNearPlayer(float argRadius) {
        return ExtensionApi::hostilesNearPlayer(argRadius);
    }

    bool ChimCppApi::isInputCaptured() {
        // The views change their state on the game thread, so another thread gets false.
        return ActorCondition::onMainThread() && ExtensionApi::inputCaptured();
    }

    bool ChimCppApi::requestCommentEx(RE::Actor* argSpeaker, const char* argEventType, const char* argDetailsJson, bool argInCombat,
        ChimApi::CommentResultCallback argCallback, void* argContext) {
        // Same bounded queue and checks as requestComment; the result reaches the callback on the game thread.
        auto& self = get();
        if (!self.reserveCall()) {
            spdlog::warn("chim_cpp_api_refused call=requestCommentEx reason=queue_full");
            return false;
        }
        ExtensionCommentOptions options;
        options.inCombat = argInCombat;
        if (argCallback) {
            options.done = [argCallback, argContext](int argResult, const std::string& argReason) {
                argCallback(argResult, argReason.c_str(), argContext);
            };
        }
        const bool queued = Papyrus::queueExtensionComment(textOf(argEventType), argSpeaker, textOf(argDetailsJson), std::move(options));
        self.finishCall(queued);
        return queued;
    }

    bool ChimCppApi::callRoute(const char* argExtensionId, const char* argMethod, const char* argPath, const char* argQueryJson,
        const char* argBodyJson, ChimApi::RouteCallback argCallback, void* argContext) {
        // The server checks the same rules again; these refuse a call that could never succeed before it is sent.
        static const std::regex EXTENSION_ID(R"(^[a-z][a-z0-9]*(-[a-z0-9]+)*$)");
        const auto id = textOf(argExtensionId);
        const auto method = textOf(argMethod);
        const auto path = textOf(argPath);
        const auto queryText = textOf(argQueryJson);
        const auto bodyText = textOf(argBodyJson);
        const auto refuse = [&id](const char* argReason) {
            spdlog::warn("chim_cpp_api_refused call=callRoute reason={} extension={}", argReason, id.substr(0, 64));
            return false;
        };
        if (id.size() > 64 || !std::regex_match(id, EXTENSION_ID)) {
            return refuse("extension_id");
        }
        if (method != "GET" && method != "POST" && method != "PUT" && method != "PATCH" && method != "DELETE") {
            return refuse("method");
        }
        if (path.size() > MAX_ROUTE_PATH_BYTES || path.find('?') != std::string::npos) {
            return refuse("path");
        }
        if (queryText.size() + bodyText.size() + path.size() > MAX_ROUTE_BYTES) {
            return refuse("too_large");
        }
        auto query = queryText.empty() ? nlohmann::json::object() : nlohmann::json::parse(queryText, nullptr, false);
        if (query.is_discarded() || !query.is_object() ||
            std::any_of(query.begin(), query.end(), [](const nlohmann::json& argValue) { return !argValue.is_string(); })) {
            return refuse("query");
        }
        auto body = bodyText.empty() ? nlohmann::json() : nlohmann::json::parse(bodyText, nullptr, false);
        if (body.is_discarded()) {
            return refuse("body");
        }
        const auto epoch = LoadEpoch::ready();
        const auto session = LoadEpoch::sessionOf(epoch);
        if (!session) {
            return refuse("not_in_game");
        }
        auto& self = get();
        if (self.routeCalls.fetch_add(1) >= MAX_ROUTE_CALLS) {
            self.routeCalls.fetch_sub(1);
            return refuse("busy");
        }
        nlohmann::json request = {{"playthrough_id", session->playthroughId}, {"session_id", session->sessionId}, {"extension_id", id},
            {"method", method}, {"path", path}};
        if (!query.empty()) {
            request["query"] = std::move(query);
        }
        if (!bodyText.empty()) {
            request["body"] = std::move(body);
        }
        // Answered on the API worker; the plugin hears it on the game thread, like the other C++ callbacks.
        const auto answered = [argCallback, argContext, id](const ApiResponse& argResponse) {
            get().routeCalls.fetch_sub(1);
            int         httpStatus = argResponse.withdrawn ? 0 : argResponse.status;
            int         routeStatus = 0;
            std::string json = "null";
            if (httpStatus == 200 && argResponse.body.is_object() && argResponse.body.value("status", nlohmann::json()).is_number_integer()) {
                routeStatus = argResponse.body["status"].get<int>();
                json = argResponse.body.value("body", nlohmann::json()).dump();
            } else if (httpStatus != 0 && !argResponse.body.is_null()) {
                json = argResponse.body.dump();
            }
            spdlog::info("chim_cpp_api_route_answered extension={} http_status={} route_status={}", id, httpStatus, routeStatus);
            if (argCallback) {
                GameTask::add(SKSE::GetTaskInterface(), [argCallback, argContext, httpStatus, routeStatus, json]() {
                    argCallback(httpStatus, routeStatus, json.c_str(), argContext);
                });
            }
        };
        if (!ApiClient::get().post(ROUTE_PATH, std::move(request), answered, epoch)) {
            self.routeCalls.fetch_sub(1);
            return refuse("not_queued");
        }
        spdlog::info("chim_cpp_api_route_called extension={} method={} path_bytes={}", id, method, path.size());
        return true;
    }
}
