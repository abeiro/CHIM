// ExtensionRpc implementation. Every method runs on the game thread (RpcDispatcher::Thread::Game), which drops a
// call that arrives while no game is loaded or after another load began; each push also names its load, and one for
// another load is answered not_in_game, so a push never reaches the wrong save.

#include "features/extensions/ExtensionRpc.h"

#include "core/Uuid.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/extensions/ChimCppApi.h"
#include "features/extensions/ExtensionActions.h"
#include "features/extensions/ExtensionApi.h"
#include "features/extensions/ExtensionTurns.h"
#include "features/extensions/NpcOverrides.h"
#include "features/narrator/NarratorDialogue.h"
#include "features/references/ReferenceResolver.h"
#include "features/rpc/RpcDispatcher.h"
#include "features/speech/SpeakerManager.h"
#include "ui/ChatView.h"

#include <algorithm>
#include <cmath>
#include <regex>

namespace chim {
    namespace {
        constexpr std::size_t MAX_NOTIFY_CHARACTERS = 160;
        constexpr std::size_t MAX_COMMENT_DETAILS_BYTES = 2048;
        constexpr std::size_t MAX_MOD_EVENT_JSON_BYTES = 4096;
        constexpr std::size_t MAX_SAY_CHARACTERS = 500;

        using PushHandler = RpcOutcome (*)(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush);

        // Number of UTF-8 characters in argText (continuation bytes are not counted).
        std::size_t characterCount(const std::string& argText) {
            return static_cast<std::size_t>(std::count_if(argText.begin(), argText.end(), [](char argByte) {
                return (static_cast<unsigned char>(argByte) & 0xC0) != 0x80;
            }));
        }

        // The accepted answer every well-formed push gets at once.
        RpcOutcome accepted() {
            return RpcOutcome::success({{"accepted", true}});
        }

        // Checks the fields every push shares, then runs argHandler. A push for another load is not_in_game.
        RpcOutcome guarded(const nlohmann::json& argParams, PushHandler argHandler) {
            static const std::regex EXTENSION_ID(R"(^[a-z][a-z0-9]*(-[a-z0-9]+)*$)");
            const auto text = [&argParams](const char* argName) {
                const auto value = argParams.value(argName, nlohmann::json());
                return value.is_string() ? value.get<std::string>() : std::string();
            };
            ExtensionRpc::Push push;
            const auto playthroughId = text("playthrough_id");
            const auto sessionId = text("session_id");
            push.extensionId = text("extension_id");
            push.requestId = text("request_id");
            if (!Uuid::isValid(playthroughId) || !Uuid::isValid(sessionId) || !Uuid::isValid(push.requestId) || push.extensionId.size() > 64 ||
                !std::regex_match(push.extensionId, EXTENSION_ID)) {
                return RpcOutcome::failure("bad_params", "playthrough_id, session_id, extension_id and request_id are required.");
            }
            const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
            if (!session || session->playthroughId != playthroughId || session->sessionId != sessionId) {
                spdlog::info("extension_push_dropped extension={} request_id={} reason=not_in_game", push.extensionId, push.requestId);
                return RpcOutcome::failure("not_in_game", "The push names a load the game no longer plays.");
            }
            push.session = *session;
            return argHandler(argParams, push);
        }

        // ext.notify {text, chat}: one HUD line; chat true also adds it to CHIM's chat as a system line.
        RpcOutcome notify(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
            const auto text = argParams.value("text", nlohmann::json());
            const auto chat = argParams.value("chat", nlohmann::json(false));
            if (!text.is_string() || text.get_ref<const std::string&>().empty() ||
                characterCount(text.get_ref<const std::string&>()) > MAX_NOTIFY_CHARACTERS || !chat.is_boolean()) {
                return RpcOutcome::failure("bad_params", "text (1-160 characters) and an optional boolean chat are required.");
            }
            const auto& line = text.get_ref<const std::string&>();
            RE::DebugNotification(line.c_str(), nullptr, false);
            if (chat.get<bool>()) {
                ChatView::addLine({}, line, "system");
            }
            spdlog::info("extension_notify extension={} request_id={} chat={} text=\"{}\"", argPush.extensionId, argPush.requestId, chat.get<bool>(),
                line);
            return accepted();
        }

        // ext.comment {speaker: {actor, character_id}, event, details}: the same path as CHIM_API.RequestComment.
        RpcOutcome comment(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
            static const std::regex EVENT_TYPE(R"(^ext\.[a-z0-9]+(-[a-z0-9]+)*\.[a-z][a-z0-9_]{0,31}$)");
            const auto eventType = argParams.value("event", nlohmann::json());
            const auto details = argParams.value("details", nlohmann::json::object());
            if (!eventType.is_string() || !std::regex_match(eventType.get_ref<const std::string&>(), EVENT_TYPE) ||
                !eventType.get_ref<const std::string&>().starts_with("ext." + argPush.extensionId + ".") || !details.is_object() ||
                details.dump().size() > MAX_COMMENT_DETAILS_BYTES) {
                return RpcOutcome::failure("bad_params", "event must be ext.<extension>.<name> of this extension and details an object up to 2 KiB.");
            }
            const auto speakerField = argParams.value("speaker", nlohmann::json());
            auto* speaker = ExtensionRpc::actorOf(speakerField.is_object() ? speakerField.value("actor", nlohmann::json()) : nlohmann::json());
            if (!speaker || speaker->IsPlayerRef()) {
                return RpcOutcome::failure("actor_not_found", "speaker.actor must name a loaded NPC.");
            }
            // Busy, fighting or ineligible speakers are skipped and logged there; the push itself was taken.
            DialogueRequests::requestExtensionComment(argPush.session, speaker, eventType.get<std::string>(), details);
            return accepted();
        }

        // ext.turn {speaker: {actor, character_id} or {narrator: true}, as_player}: kept until the floor is free.
        RpcOutcome turn(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
            return ExtensionTurns::get().accept(argParams, argPush);
        }

        // ext.mod_event {event, str_arg, num_arg}: sends event, which must be CHIM_Ext_<snake id>_<name> of this extension.
        RpcOutcome modEvent(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
            static const std::regex NAME(R"(^[A-Za-z0-9_]{1,64}$)");
            auto snake = argPush.extensionId;
            std::replace(snake.begin(), snake.end(), '-', '_');
            const auto prefix = "CHIM_Ext_" + snake + "_";
            const auto event = argParams.value("event", nlohmann::json());
            const auto text = argParams.value("str_arg", nlohmann::json(""));
            const auto number = argParams.value("num_arg", nlohmann::json(0.0));
            if (!event.is_string() || !event.get_ref<const std::string&>().starts_with(prefix) ||
                !std::regex_match(event.get_ref<const std::string&>().substr(prefix.size()), NAME) || !text.is_string() ||
                text.get_ref<const std::string&>().size() > MAX_MOD_EVENT_JSON_BYTES || !number.is_number() || !std::isfinite(number.get<double>())) {
                return RpcOutcome::failure("bad_params", "event CHIM_Ext_<snake id>_<name>, str_arg up to 4 KiB and a finite num_arg are required.");
            }
            ExtensionApi::sendModEvent(event.get<std::string>(), text.get<std::string>(), static_cast<float>(number.get<double>()));
            // SKSE plugins of the extension hear it through ChimApiV1 too, by the name without the prefix.
            ChimCppApi::get().deliver(argPush.extensionId, ChimApi::PushKind::MOD_EVENT, event.get_ref<const std::string&>().substr(prefix.size()),
                nlohmann::json{{"str_arg", text}, {"num_arg", number}}.dump());
            spdlog::info("extension_mod_event extension={} request_id={} event={} bytes={}", argPush.extensionId, argPush.requestId,
                event.get_ref<const std::string&>(), text.get_ref<const std::string&>().size());
            return accepted();
        }

        // ext.override {op: "begin", scope_id, actor, character_id, key, value} or {op: "end", scope_id}.
        RpcOutcome scopedOverride(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
            const auto op = argParams.value("op", nlohmann::json());
            const auto scope = argParams.value("scope_id", nlohmann::json());
            if (!op.is_string() || !scope.is_string()) {
                return RpcOutcome::failure("bad_params", "op and scope_id are required.");
            }
            if (op == "end") {
                NpcOverrides::get().end(scope.get<std::string>(), NpcOverrides::Source::Server);
                return accepted();
            }
            const auto key = argParams.value("key", nlohmann::json());
            const auto value = argParams.value("value", nlohmann::json());
            if (op != "begin" || !key.is_string() || !value.is_string()) {
                return RpcOutcome::failure("bad_params", "op must be begin or end; begin needs key and value as strings.");
            }
            auto* actor = ExtensionRpc::actorOf(argParams.value("actor", nlohmann::json()));
            if (!actor || actor->IsPlayerRef()) {
                return RpcOutcome::failure("actor_not_found", "actor must name a loaded NPC.");
            }
            if (!NpcOverrides::get().begin(actor->GetFormID(), key.get<std::string>(), value.get<std::string>(), scope.get<std::string>(),
                    NpcOverrides::Source::Server)) {
                return RpcOutcome::failure("bad_params", "The override was refused; see the plugin log.");
            }
            spdlog::info("extension_override_pushed extension={} request_id={} scope_id={}", argPush.extensionId, argPush.requestId,
                scope.get_ref<const std::string&>());
            return accepted();
        }

        // ext.say {speaker: {actor, character_id} or {narrator: true}, text, audio_file}: queues one fixed line on the speech
        // queue, as a dialogue result's line. audio_file is a file name under the server's audio cache; "" shows text only.
        RpcOutcome say(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
            static const std::regex AUDIO_FILE(R"(^[A-Za-z0-9_-][A-Za-z0-9_.-]{0,127}$)");
            const auto text = argParams.value("text", nlohmann::json());
            const auto audio = argParams.value("audio_file", nlohmann::json(""));
            if (!text.is_string() || text.get_ref<const std::string&>().empty() || characterCount(text.get_ref<const std::string&>()) > MAX_SAY_CHARACTERS ||
                !audio.is_string() || (!audio.get_ref<const std::string&>().empty() &&
                    (!std::regex_match(audio.get_ref<const std::string&>(), AUDIO_FILE) || audio.get_ref<const std::string&>().find("..") != std::string::npos))) {
                return RpcOutcome::failure("bad_params", "text (1-500 characters) and audio_file (a cache file name or \"\") are required.");
            }
            const auto speakerField = argParams.value("speaker", nlohmann::json());
            SpeechLine line;
            if (speakerField.is_object() && speakerField.value("narrator", nlohmann::json(false)) == true) {
                line.speakerId = SpeechLine::NARRATOR_ID;
            } else {
                auto* speaker = ExtensionRpc::actorOf(speakerField.is_object() ? speakerField.value("actor", nlohmann::json()) : nlohmann::json());
                if (!speaker || speaker->IsPlayerRef()) {
                    return RpcOutcome::failure("actor_not_found", "speaker.actor must name a loaded NPC, or speaker.narrator be true.");
                }
                line.speakerId = speaker->GetFormID();
            }
            line.text = text.get<std::string>();
            line.audioPath = audio.get<std::string>();
            line.utteranceId = "ext-" + argPush.requestId;
            line.originEpoch = argPush.session.localEpoch;
            // The speaker reports a full queue and logs a refusal; a skipped line (muted, busy mouth, gone) is logged there.
            if (!SpeakerManager::get().say(std::move(line))) {
                return RpcOutcome::failure("busy", "The speech queue did not take the line.");
            }
            spdlog::info("extension_say extension={} request_id={} speaker={} audio={}", argPush.extensionId, argPush.requestId,
                speakerField.dump().substr(0, 120), !audio.get_ref<const std::string&>().empty());
            return accepted();
        }

        // ext.interrupt {target: {all: true}, {narrator: true} or {actor, character_id}}: stops the target's speech and
        // drops its waiting lines.
        RpcOutcome interrupt(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
            const auto target = argParams.value("target", nlohmann::json());
            if (!target.is_object()) {
                return RpcOutcome::failure("bad_params", "target is required.");
            }
            if (target.value("all", nlohmann::json(false)) == true) {
                SpeakerManager::get().stopAll();
            } else if (target.value("narrator", nlohmann::json(false)) == true) {
                // A narrator reply still being prepared counts as waiting narration, so it is cancelled with the lines.
                NarratorDialogue::cancel(argPush.session, "extension_interrupt");
                SpeakerManager::get().stopSpeaker(SpeechLine::NARRATOR_ID);
            } else {
                auto* actor = ExtensionRpc::actorOf(target.value("actor", nlohmann::json()));
                if (!actor || actor->IsPlayerRef()) {
                    return RpcOutcome::failure("actor_not_found", "target.actor must name a loaded NPC.");
                }
                SpeakerManager::get().stopSpeaker(actor->GetFormID());
            }
            spdlog::info("extension_interrupt extension={} request_id={} target={}", argPush.extensionId, argPush.requestId, target.dump().substr(0, 120));
            return accepted();
        }

        // ext.action: checked and run by ExtensionActions.
        RpcOutcome action(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
            return ExtensionActions::get().dispatch(argParams, argPush);
        }

        // Registers argHandler for argMethod behind the shared checks.
        template <PushHandler HANDLER>
        void add(const char* argMethod) {
            RpcDispatcher::get().add(argMethod, RpcDispatcher::Thread::Game, [](const nlohmann::json& argParams) {
                return guarded(argParams, HANDLER);
            });
        }
    }

    RE::Actor* ExtensionRpc::actorOf(const nlohmann::json& argReference) {
        // The server sends the actor's plugin and local refid; a runtime actor has plugin "" and its full rid.
        if (!argReference.is_object()) {
            return nullptr;
        }
        const auto plugin = argReference.value("plugin", nlohmann::json());
        const auto refid = argReference.value("refid", nlohmann::json());
        if (!plugin.is_string() || !refid.is_string()) {
            return nullptr;
        }
        const auto formId = ReferenceResolver::parseRid(refid.get_ref<const std::string&>());
        if (!formId) {
            return nullptr;
        }
        if (plugin.get_ref<const std::string&>().empty()) {
            return ReferenceResolver::isRuntimeForm(*formId) ? ReferenceResolver::findActor(*formId) : nullptr;
        }
        return ReferenceResolver::findActor(plugin.get_ref<const std::string&>(), *formId);
    }

    void ExtensionRpc::install() {
        // Each push reads or changes the game, so each runs on the game thread.
        add<notify>(NOTIFY_METHOD);
        add<comment>(COMMENT_METHOD);
        add<turn>(TURN_METHOD);
        add<modEvent>(MOD_EVENT_METHOD);
        add<scopedOverride>(OVERRIDE_METHOD);
        add<action>(ACTION_METHOD);
        add<say>(SAY_METHOD);
        add<interrupt>(INTERRUPT_METHOD);
    }
}
