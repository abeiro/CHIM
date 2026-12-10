// ExtensionRpc implementation. Every method runs on the game thread (RpcDispatcher::Thread::Game), which also drops a
// call that arrives while no game is loaded or after another load began, so a push never reaches the wrong save.

#include "features/extensions/ExtensionRpc.h"

#include "core/LoadEpoch.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/extensions/ExtensionActions.h"
#include "features/extensions/ExtensionApi.h"
#include "features/extensions/NpcOverrides.h"
#include "features/references/ReferenceResolver.h"
#include "features/rpc/RpcDispatcher.h"
#include "ui/ChatView.h"

#include <algorithm>
#include <cmath>
#include <regex>

namespace chim {
    namespace {
        constexpr std::size_t MAX_NOTIFY_CHARACTERS = 160;
        constexpr std::size_t MAX_COMMENT_DETAILS_BYTES = 2048;
        constexpr std::size_t MAX_MOD_EVENT_JSON_BYTES = 4096;

        // The extension id of a push, or nothing when it is missing or malformed.
        std::optional<std::string> extensionOf(const nlohmann::json& argParams) {
            static const std::regex EXTENSION_ID(R"(^[a-z][a-z0-9]*(-[a-z0-9]+)*$)");
            const auto value = argParams.value("extension", nlohmann::json());
            if (!value.is_string() || value.get_ref<const std::string&>().size() > 64 ||
                !std::regex_match(value.get_ref<const std::string&>(), EXTENSION_ID)) {
                return std::nullopt;
            }
            return value.get<std::string>();
        }

        // The loaded actor a {"rid": "<8 hex>"} field names, or nullptr.
        RE::Actor* actorOf(const nlohmann::json& argReference) {
            const auto rid = argReference.is_object() ? argReference.value("rid", nlohmann::json()) : nlohmann::json();
            const auto formId = rid.is_string() ? ReferenceResolver::parseRid(rid.get<std::string>()) : std::nullopt;
            return formId ? RE::TESForm::LookupByID<RE::Actor>(*formId) : nullptr;
        }

        // Number of UTF-8 characters in argText (continuation bytes are not counted).
        std::size_t characterCount(const std::string& argText) {
            return static_cast<std::size_t>(std::count_if(argText.begin(), argText.end(), [](char argByte) {
                return (static_cast<unsigned char>(argByte) & 0xC0) != 0x80;
            }));
        }

        // ext.notify {extension, text, chat}: one HUD line; chat true also adds it to CHIM's chat as a system line.
        RpcOutcome notify(const nlohmann::json& argParams) {
            const auto extension = extensionOf(argParams);
            const auto text = argParams.value("text", nlohmann::json());
            const auto chat = argParams.value("chat", nlohmann::json(false));
            if (!extension || !text.is_string() || text.get_ref<const std::string&>().empty() ||
                characterCount(text.get_ref<const std::string&>()) > MAX_NOTIFY_CHARACTERS || !chat.is_boolean()) {
                return RpcOutcome::failure("bad_params", "extension, text (1-160 characters) and an optional boolean chat are required.");
            }
            const auto& line = text.get_ref<const std::string&>();
            RE::DebugNotification(line.c_str(), nullptr, false);
            if (chat.get<bool>()) {
                ChatView::addLine({}, line, "system");
            }
            spdlog::info("extension_notify extension={} chat={} text=\"{}\"", *extension, chat.get<bool>(), line);
            return RpcOutcome::success({{"shown", true}});
        }

        // ext.comment {extension, speaker, event_type, details}: the same path as CHIM_API.RequestComment.
        RpcOutcome comment(const nlohmann::json& argParams) {
            static const std::regex EVENT_TYPE(R"(^ext\.[a-z0-9]+(-[a-z0-9]+)*\.[a-z][a-z0-9_]{0,31}$)");
            const auto extension = extensionOf(argParams);
            const auto eventType = argParams.value("event_type", nlohmann::json());
            const auto details = argParams.value("details", nlohmann::json::object());
            if (!extension || !eventType.is_string() || !std::regex_match(eventType.get_ref<const std::string&>(), EVENT_TYPE) ||
                !eventType.get_ref<const std::string&>().starts_with("ext." + *extension + ".") || !details.is_object() ||
                details.dump().size() > MAX_COMMENT_DETAILS_BYTES) {
                return RpcOutcome::failure("bad_params", "event_type must be ext.<extension>.<name> of this extension and details an object up to 2 KiB.");
            }
            auto* speaker = actorOf(argParams.value("speaker", nlohmann::json()));
            if (!speaker || speaker->IsPlayerRef()) {
                return RpcOutcome::failure("actor_not_found", "speaker must name a loaded NPC as {\"rid\"}.");
            }
            const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
            if (!session) {
                return RpcOutcome::failure("not_ready", "No game is loaded.");
            }
            const bool queued = DialogueRequests::requestExtensionComment(*session, speaker, eventType.get<std::string>(), details);
            return RpcOutcome::success({{"queued", queued}});
        }

        // ext.mod_event {extension, name, json, num}: sends CHIM_Ext_<snake>_<name> with the JSON as strArg.
        RpcOutcome modEvent(const nlohmann::json& argParams) {
            static const std::regex NAME(R"(^[A-Za-z0-9_]{1,64}$)");
            const auto extension = extensionOf(argParams);
            const auto name = argParams.value("name", nlohmann::json());
            const auto json = argParams.value("json", nlohmann::json::object());
            const auto number = argParams.value("num", nlohmann::json(0.0));
            if (!extension || !name.is_string() || !std::regex_match(name.get_ref<const std::string&>(), NAME) || !json.is_object() ||
                !number.is_number() || !std::isfinite(number.get<double>())) {
                return RpcOutcome::failure("bad_params", "extension, name, a JSON object and a finite num are required.");
            }
            const auto text = json.dump();
            if (text.size() > MAX_MOD_EVENT_JSON_BYTES) {
                return RpcOutcome::failure("bad_params", "json is larger than 4 KiB.");
            }
            auto snake = *extension;
            std::replace(snake.begin(), snake.end(), '-', '_');
            const auto eventName = "CHIM_Ext_" + snake + "_" + name.get<std::string>();
            ExtensionApi::sendModEvent(eventName, text, static_cast<float>(number.get<double>()));
            spdlog::info("extension_mod_event extension={} event={} bytes={}", *extension, eventName, text.size());
            return RpcOutcome::success({{"sent", true}});
        }

        // ext.override {extension, op: "begin", actor, key, value, scope_id} or {extension, op: "end", scope_id}.
        RpcOutcome scopedOverride(const nlohmann::json& argParams) {
            const auto extension = extensionOf(argParams);
            const auto op = argParams.value("op", nlohmann::json());
            const auto scope = argParams.value("scope_id", nlohmann::json());
            if (!extension || !op.is_string() || !scope.is_string()) {
                return RpcOutcome::failure("bad_params", "extension, op and scope_id are required.");
            }
            if (op == "end") {
                return RpcOutcome::success({{"ended", NpcOverrides::get().end(scope.get<std::string>(), "server")}});
            }
            const auto key = argParams.value("key", nlohmann::json());
            const auto value = argParams.value("value", nlohmann::json());
            if (op != "begin" || !key.is_string() || !value.is_string()) {
                return RpcOutcome::failure("bad_params", "op must be begin or end; begin needs key and value as strings.");
            }
            auto* actor = actorOf(argParams.value("actor", nlohmann::json()));
            if (!actor || actor->IsPlayerRef()) {
                return RpcOutcome::failure("actor_not_found", "actor must name a loaded NPC as {\"rid\"}.");
            }
            const bool applied = NpcOverrides::get().begin(actor->GetFormID(), key.get<std::string>(), value.get<std::string>(), scope.get<std::string>(),
                "server");
            return RpcOutcome::success({{"applied", applied}});
        }
    }

    void ExtensionRpc::install() {
        // Each push reads or changes the game, so each runs on the game thread.
        auto& dispatcher = RpcDispatcher::get();
        dispatcher.add(NOTIFY_METHOD, RpcDispatcher::Thread::Game, notify);
        dispatcher.add(COMMENT_METHOD, RpcDispatcher::Thread::Game, comment);
        dispatcher.add(MOD_EVENT_METHOD, RpcDispatcher::Thread::Game, modEvent);
        dispatcher.add(OVERRIDE_METHOD, RpcDispatcher::Thread::Game, scopedOverride);
        dispatcher.add(ACTION_METHOD, RpcDispatcher::Thread::Game, [](const nlohmann::json& argParams) {
            return ExtensionActions::get().dispatch(argParams);
        });
    }
}
