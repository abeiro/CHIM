// ExtensionTurns implementation. Turns are asked for on the game thread from the player update; the server's answer
// arrives on the API worker and only marks the turn done or due again. A turn of another load is dropped.

#include "features/extensions/ExtensionTurns.h"

#include "core/Text.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/narrator/NarratorDialogue.h"
#include "features/rpc/RpcDispatcher.h"
#include "net/ApiClient.h"
#include "ui/ChatView.h"

#include <algorithm>
#include <format>

namespace chim {
    ExtensionTurns& ExtensionTurns::get() {
        static ExtensionTurns instance;
        return instance;
    }

    RpcOutcome ExtensionTurns::accept(const nlohmann::json& argParams, const ExtensionRpc::Push& argPush) {
        // Params besides the shared ones: speaker {actor, character_id} or {narrator: true}, as_player (string or null).
        const auto speaker = argParams.value("speaker", nlohmann::json());
        const auto asPlayer = argParams.value("as_player", nlohmann::json());
        if (!speaker.is_object() || (!asPlayer.is_null() && !asPlayer.is_string()) ||
            (asPlayer.is_string() && asPlayer.get_ref<const std::string&>().size() > MAX_AS_PLAYER_BYTES)) {
            return RpcOutcome::failure("bad_params", "speaker and an optional as_player text are required.");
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
        }
        const auto now = std::chrono::steady_clock::now();
        turn.nextTry = now;
        turn.deadline = now + LIFETIME;
        {
            std::lock_guard lock(mutex);
            if (std::any_of(waiting.begin(), waiting.end(), [&](const Turn& argTurn) { return argTurn.turnId == turn.turnId; })) {
                return RpcOutcome::failure("duplicate_request", "This turn is already waiting.");
            }
            if (waiting.size() >= MAX_WAITING) {
                return RpcOutcome::failure("busy", "Too many extension turns are waiting.");
            }
            waiting.push_back(turn);
        }
        spdlog::info("extension_turn_accepted turn_id={} extension={} speaker={} as_player={}", turn.turnId, turn.extensionId,
            turn.narrator ? std::string("narrator") : std::format("{:08X}", turn.actorId), !turn.asPlayer.empty());
        return RpcOutcome::success({{"accepted", true}});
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
            if (turn.narrator) {
                queued = NarratorDialogue::requestExtensionTurn(turn.session, turnId, [turnId](int argStatus, const std::string& argReason) {
                    get().onAnswer(turnId, argStatus, argReason);
                });
            } else if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(turn.actorId)) {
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
