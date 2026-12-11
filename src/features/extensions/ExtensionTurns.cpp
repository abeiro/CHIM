// ExtensionTurns implementation. Turns are asked for on the game thread from the player update; the server's answer
// arrives on the API worker and only marks the turn done or due again. A turn of another load is dropped. A Director
// scene has no answer here: once DirectorSceneRequest queued it, the scene's own path owns it.

#include "features/extensions/ExtensionTurns.h"

#include "core/Text.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/narrator/NarratorDialogue.h"
#include "features/rpc/RpcDispatcher.h"
#include "net/ApiClient.h"
#include "ui/ChatView.h"

#include "features/references/ReferenceResolver.h"

#include <algorithm>
#include <format>

namespace chim {
    ExtensionTurns& ExtensionTurns::get() {
        static ExtensionTurns instance;
        return instance;
    }

    RpcOutcome ExtensionTurns::accept(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
        // Params besides the shared ones: speaker {actor, character_id} or {narrator: true}, as_player (string or null),
        // and for a full NPC turn full true, line (the text to send) and rechat.
        const auto speaker = argParams.value("speaker", nlohmann::json());
        const auto asPlayer = argParams.value("as_player", nlohmann::json());
        const auto full = argParams.value("full", nlohmann::json(false));
        const auto line = argParams.value("line", nlohmann::json());
        const auto rechat = argParams.value("rechat", nlohmann::json(true));
        // UTF-8 characters: every byte that does not continue a character starts one.
        const auto tooLong = [](const nlohmann::json& argText) {
            const auto& text = argText.get_ref<const std::string&>();
            return std::ranges::count_if(text, [](char argByte) { return (static_cast<unsigned char>(argByte) & 0xC0) != 0x80; }) >
                static_cast<std::ptrdiff_t>(MAX_AS_PLAYER_CHARACTERS);
        };
        if (!speaker.is_object() || (!asPlayer.is_null() && !asPlayer.is_string()) || (asPlayer.is_string() && tooLong(asPlayer)) ||
            !full.is_boolean() || !rechat.is_boolean() ||
            (full == true && (!line.is_string() || line.get_ref<const std::string&>().empty() || tooLong(line)))) {
            return RpcOutcome::failure("bad_params", "speaker, an optional as_player text and, for a full turn, its line are required.");
        }
        Turn turn;
        turn.turnId = argPush.requestId;
        turn.extensionId = argPush.extensionId;
        turn.session = argPush.session;
        turn.narrator = speaker.value("narrator", nlohmann::json(false)) == true;
        // The narrator ignores as_player, as the server does.
        turn.asPlayer = asPlayer.is_string() && !turn.narrator ? asPlayer.get<std::string>() : std::string();
        if (!turn.narrator) {
            const auto characterId = speaker.value("character_id", nlohmann::json());
            auto*      actor = ExtensionRpc::actorOf(speaker.value("actor", nlohmann::json()));
            if (!characterId.is_number_integer() || characterId.get<std::int64_t>() <= 0) {
                return RpcOutcome::failure("bad_params", "speaker needs actor and character_id, or narrator true.");
            }
            if (!actor || actor->IsPlayerRef()) {
                return RpcOutcome::failure("actor_not_found", "speaker.actor must name a loaded NPC.");
            }
            turn.actorId = actor->GetFormID();
            turn.characterId = characterId.get<std::int64_t>();
            // The server's line is the as_player text, or a marker that is never shown when as_player is null.
            turn.full = full == true;
            turn.line = turn.full ? line.get<std::string>() : std::string();
            turn.rechat = rechat == true;
        }
        const auto turnId = turn.turnId;
        const auto log = std::format("extension_turn_accepted turn_id={} extension={} speaker={} as_player={} full={}", turn.turnId,
            turn.extensionId, turn.narrator ? std::string("narrator") : std::format("{:08X}", turn.actorId), !turn.asPlayer.empty(), turn.full);
        if (auto refused = keep(std::move(turn))) {
            return *refused;
        }
        spdlog::info("{}", log);
        return RpcOutcome::success({{"accepted", true}});
    }

    RpcOutcome ExtensionTurns::acceptDirector(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
        // Params besides the shared ones: moment_id, roster [{actor, character_id}] in speaking order, expires_in_seconds.
        const auto moment = argParams.value("moment_id", nlohmann::json());
        const auto roster = argParams.value("roster", nlohmann::json());
        const auto expires = argParams.value("expires_in_seconds", nlohmann::json(120));
        if (!moment.is_string() || moment.get_ref<const std::string&>().empty() || moment.get_ref<const std::string&>().size() > 64 ||
            !roster.is_array() || roster.empty() || roster.size() > DirectorSceneRequest::MAX_ACTORS || !expires.is_number_integer() ||
            expires.get<std::int64_t>() < 1) {
            return RpcOutcome::failure("bad_params", "moment_id, a roster of 1-6 actors and expires_in_seconds are required.");
        }
        Turn turn;
        turn.turnId = argPush.requestId;
        turn.extensionId = argPush.extensionId;
        turn.session = argPush.session;
        turn.momentId = moment.get<std::string>();
        for (const auto& member : roster) {
            const auto characterId = member.is_object() ? member.value("character_id", nlohmann::json()) : nlohmann::json();
            auto*      actor = member.is_object() ? ExtensionRpc::actorOf(member.value("actor", nlohmann::json())) : nullptr;
            if (!characterId.is_number_integer() || characterId.get<std::int64_t>() <= 0) {
                return RpcOutcome::failure("bad_params", "Every roster entry needs actor and character_id.");
            }
            if (!actor || actor->IsPlayerRef() || actor->GetHandle().native_handle() == 0) {
                return RpcOutcome::failure("actor_not_found", "Every roster actor must be a loaded NPC.");
            }
            DirectorSceneRequest::MomentActor cast;
            cast.formId = actor->GetFormID();
            cast.nativeHandle = actor->GetHandle().native_handle();
            cast.rid = ReferenceResolver::toRid(cast.formId);
            cast.characterId = characterId.get<std::int64_t>();
            turn.cast.push_back(std::move(cast));
        }
        // The server keeps the moment for expires_in_seconds; the game stops asking a little earlier.
        const auto now = std::chrono::steady_clock::now();
        const auto lifetime = std::min<std::chrono::seconds>(LIFETIME, std::chrono::seconds(std::max<std::int64_t>(expires.get<std::int64_t>() - 5, 1)));
        turn.nextTry = now;
        turn.deadline = now + lifetime;
        const auto log = std::format("extension_director_accepted turn_id={} extension={} moment={} actors={}", turn.turnId, turn.extensionId,
            turn.momentId, turn.cast.size());
        if (auto refused = keep(std::move(turn))) {
            return *refused;
        }
        spdlog::info("{}", log);
        return RpcOutcome::success({{"accepted", true}});
    }

    std::optional<RpcOutcome> ExtensionTurns::keep(Turn argTurn) {
        // A due time and a deadline the caller did not set start now.
        const auto now = std::chrono::steady_clock::now();
        if (argTurn.deadline == std::chrono::steady_clock::time_point{}) {
            argTurn.nextTry = now;
            argTurn.deadline = now + LIFETIME;
        }
        std::lock_guard lock(mutex);
        if (std::any_of(waiting.begin(), waiting.end(), [&](const Turn& argWaiting) { return argWaiting.turnId == argTurn.turnId; })) {
            return RpcOutcome::failure("duplicate_request", "This turn is already waiting.");
        }
        if (waiting.size() >= MAX_WAITING) {
            return RpcOutcome::failure("busy", "Too many extension turns are waiting.");
        }
        waiting.push_back(std::move(argTurn));
        return std::nullopt;
    }

    void ExtensionTurns::poll() {
        // Copies the due turns under the lock; the requests themselves are made without it.
        const auto now = std::chrono::steady_clock::now();
        std::vector<Turn> due;
        {
            std::lock_guard lock(mutex);
            if (waiting.empty()) {
                return;
            }
            std::erase_if(waiting, [now](const Turn& argTurn) {
                const char* reason = nullptr;
                if (!LoadEpoch::matches(argTurn.session)) {
                    reason = "load";
                } else if (now >= argTurn.deadline) {
                    reason = "expired";
                }
                if (reason) {
                    spdlog::info("extension_turn_dropped turn_id={} reason={}", argTurn.turnId, reason);
                }
                return reason != nullptr;
            });
            for (auto& turn : waiting) {
                if (!turn.asked && now >= turn.nextTry) {
                    turn.asked = true;
                    due.push_back(turn);
                }
            }
        }
        for (const auto& turn : due) {
            const auto turnId = turn.turnId;
            bool queued = false;
            if (!turn.momentId.empty()) {
                // The scene's own request path owns it once queued; nothing answers here, so the turn ends.
                const auto* busy = DialogueRequests::unpromptedFloorBusy(turn.session);
                if (!busy && DirectorSceneRequest::sendMoment(turn.momentId, turn.cast, turn.session)) {
                    spdlog::info("extension_director_requested turn_id={} moment={}", turnId, turn.momentId);
                    std::lock_guard lock(mutex);
                    std::erase_if(waiting, [&turnId](const Turn& argTurn) { return argTurn.turnId == turnId; });
                    continue;
                }
                spdlog::debug("extension_director_waiting turn_id={} reason={}", turnId, busy ? busy : "not_queued");
            } else if (turn.narrator) {
                queued = NarratorDialogue::requestExtensionTurn(turn.session, turnId, [turnId](int argStatus, const std::string& argReason) {
                    get().onAnswer(turnId, argStatus, argReason);
                });
            } else if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(turn.actorId); actor && turn.full) {
                // A full turn: the player's typed line to the speaker, shown only when the extension gave its words.
                ExtensionTurnLine line;
                line.turnId = turnId;
                line.characterId = turn.characterId;
                line.line = turn.line;
                line.showLine = !turn.asPlayer.empty() && !turn.shown;
                line.rechat = turn.rechat;
                line.answer = [turnId](const ApiResponse& argResponse) {
                    get().onAnswer(turnId, argResponse.withdrawn ? 0 : argResponse.status, std::string());
                };
                queued = DialogueRequests::requestFullExtensionTurn(turn.session, actor, std::move(line));
                if (queued && !turn.asPlayer.empty()) {
                    std::lock_guard lock(mutex);
                    for (auto& kept : waiting) {
                        if (kept.turnId == turnId) {
                            kept.shown = true;
                        }
                    }
                }
            } else if (actor) {
                queued = DialogueRequests::requestExtensionTurn(turn.session, actor, turn.characterId, turnId, [turnId](const ApiResponse& argResponse) {
                    const bool skip = argResponse.status == 200 && argResponse.body.is_object();
                    get().onAnswer(turnId, argResponse.status, skip ? argResponse.body.value("reason", std::string()) : std::string());
                });
                // The player's line is shown once, when the turn is first really asked for.
                if (queued && !turn.shown && !turn.asPlayer.empty()) {
                    auto* player = RE::PlayerCharacter::GetSingleton();
                    ChatView::addLine(player ? Text::from(player->GetDisplayFullName()) : std::string(), turn.asPlayer, "player");
                    std::lock_guard lock(mutex);
                    for (auto& kept : waiting) {
                        if (kept.turnId == turnId) {
                            kept.shown = true;
                        }
                    }
                }
            }
            if (!queued) {
                std::lock_guard lock(mutex);
                for (auto& kept : waiting) {
                    if (kept.turnId == turnId) {
                        kept.asked = false;
                        kept.nextTry = now + RETRY_DELAY;
                    }
                }
            }
        }
    }

    void ExtensionTurns::onAnswer(const std::string& argTurnId, int argStatus, const std::string& argReason) {
        // No answer (status 0) is treated like busy: the turn is still the server's until it is handed out.
        std::lock_guard lock(mutex);
        const auto found = std::find_if(waiting.begin(), waiting.end(), [&](const Turn& argTurn) { return argTurn.turnId == argTurnId; });
        if (found == waiting.end()) {
            return;
        }
        if (argStatus == 0 || (argStatus == 200 && argReason == "busy")) {
            found->asked = false;
            found->nextTry = std::chrono::steady_clock::now() + RETRY_DELAY;
            spdlog::info("extension_turn_waiting turn_id={} reason=server_busy status={}", argTurnId, argStatus);
            return;
        }
        spdlog::info("extension_turn_done turn_id={} status={} reason={}", argTurnId, argStatus, argReason.empty() ? "-" : argReason);
        waiting.erase(found);
    }
}
