// Observes one player encounter and owns the single automatic NPC comment: a follower's remark after a fight,
// or one nearby NPC's line for an idle moment the narrator handed over.
#include "features/dialogue/DialogueRequests.h"

#include "core/AgentRegistry.h"
#include "core/Config.h"
#include "core/Uuid.h"
#include "features/context/ContextEvents.h"
#include "features/dialogue/PushToTalk.h"
#include "features/narrator/NarratorDialogue.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "features/speech/SpeakerManager.h"
#include "net/ApiClient.h"
#include "net/ServerSocket.h"
#include "skyrim/ActorCondition.h"
#include <thread>

namespace chim {
    namespace {
        using Clock = std::chrono::steady_clock;
        constexpr auto SAMPLE_INTERVAL = std::chrono::milliseconds(100);
        constexpr auto QUIET_TIME = std::chrono::seconds(3);
        constexpr auto START_TIMEOUT = std::chrono::seconds(15);
        constexpr std::size_t MAX_COMPANIONS = 16;
        constexpr std::size_t MAX_ACTORS_SCANNED = 128;
        constexpr auto REQUEST_PATH = "/api/v1/dialogue/request";
        constexpr auto CANCEL_PATH = "/api/v1/dialogue/cancel";

        // Only the guarded game-thread update reads and writes these encounter fields.
        struct Encounter {
            std::uint64_t epoch = 0;
            RE::TESObjectCELL* cell = nullptr;
            std::vector<RE::ActorHandle> companions;
            std::optional<Clock::time_point> quietSince;
            Clock::time_point nextSample{};
            bool tracking = false;
            bool suppressed = false;
        };
        Encounter encounter;

        // Immutable identity travels to the API and speaker threads. They only read atomics
        // and never resolve handles; the game thread rechecks native state. An idle comment has no
        // encounter companions and its speaker need not be a follower.
        struct Comment {
            bool idle = false;
            LoadSession session;
            RE::ActorHandle speaker;
            std::vector<RE::ActorHandle> companions;
            std::string rid;
            std::string chain;
            std::int64_t character = 0;
            // Idle only: the server registration the speaker was chosen under.
            std::string registration;
            std::int64_t gamets = 0;
            std::int64_t gametm = 0;
            std::uint64_t input = 0;
            std::uint64_t connection = 0;
            Clock::time_point expires;
            std::atomic_bool claimed{false};
            std::atomic_bool started{false};
            std::atomic_bool settled{false};
            std::atomic_uint64_t validationRequested{0};
            std::atomic_uint64_t validationPassed{0};
        };
        std::atomic<std::shared_ptr<Comment>> pending;
        std::atomic_uint64_t inputGeneration{0};
        // The newest idle occurrence handed to requestNpcBored; game thread only. One occurrence is used once.
        std::string lastIdleOccurrence;

        // The search bit distinguishes active pursuit from a truly quiet encounter on 1.6.1170.
        bool fighting(const RE::Actor& actor) {
            return !actor.IsDead() && (actor.IsInCombat() ||
                actor.GetActorRuntimeData().boolBits.all(RE::Actor::BOOL_BITS::kSearchingInCombat));
        }

        // Companions that leave the player or cannot be resolved are never eligible to speak.
        bool nearbyCompanion(const RE::PlayerCharacter& player, const RE::Actor& actor) {
            const float distance = Config::get().listenDistance;
            return !actor.IsPlayerRef() && !actor.IsDead() && actor.Is3DLoaded() && actor.IsPlayerTeammate() &&
                actor.GetParentCell() == player.GetParentCell() &&
                actor.GetPosition().GetSquaredDistance(player.GetPosition()) <= distance * distance;
        }

        // Safe on the API and audio threads; a new turn, load or connection retires the exact owner.
        bool current(const std::shared_ptr<Comment>& comment) {
            return pending.load() == comment && inputGeneration.load() == comment->input &&
                LoadEpoch::matches(comment->session) && ServerSocket::get().connectionEpoch() == comment->connection &&
                (comment->started.load() || Clock::now() < comment->expires);
        }

        // Recheck the exact native speaker and every encounter participant at playback boundaries.
        bool actorsCurrent(const Comment& comment, RE::PlayerCharacter& player) {
            const auto actor = comment.speaker.get();
            if (!actor || fighting(player) || ReferenceResolver::toRid(actor->GetFormID()) != comment.rid) {
                return false;
            }
            if (comment.idle) {
                // The idle speaker must still pass the rules it was chosen by, as the same character.
                const auto speaker = DialogueRequests::idleSpeaker(actor.get(), comment.session);
                if (!speaker || fighting(*actor) || speaker->characterId != comment.character ||
                    speaker->registration != comment.registration) {
                    return false;
                }
            } else {
                if (!nearbyCompanion(player, *actor)) {
                    return false;
                }
                const auto registered = AgentRegistry::get().find(comment.rid);
                if (!registered || !registered->active || registered->state != Agent::State::MANAGED ||
                    registered->characterId != comment.character || registered->sessionId != comment.session.sessionId) {
                    return false;
                }
            }
            for (const auto& handle : comment.companions) {
                const auto participant = handle.get();
                if (!participant || fighting(*participant)) {
                    return false;
                }
            }
            // A different teammate can resume fighting before the player's own flag updates.
            auto* process = RE::ProcessLists::GetSingleton();
            if (!process || process->highActorHandles.size() > MAX_ACTORS_SCANNED) {
                return false;
            }
            return std::none_of(process->highActorHandles.begin(), process->highActorHandles.end(), [&](const auto& handle) {
                const auto companion = handle.get();
                return companion && nearbyCompanion(player, *companion) && fighting(*companion);
            });
        }

        // Only the owner can retire this chain or stop its audio, even if a late callback follows a new encounter.
        void retire(const std::shared_ptr<Comment>& comment, bool notifyServer) {
            auto expected = comment;
            if (!pending.compare_exchange_strong(expected, nullptr)) {
                return;
            }
            SpeakerManager::get().stopObsoleteCompanionComment();
            if (notifyServer && LoadEpoch::matches(comment->session)) {
                ApiClient::get().post(CANCEL_PATH, {{"type", "dialogue.cancel"}, {"companion_comment_only", true},
                    {"playthrough_id", comment->session.playthroughId}, {"session_id", comment->session.sessionId},
                    {"chain_id", comment->chain}, {"gamets", comment->gamets}, {"gametm", comment->gametm}},
                    nullptr, comment->session.localEpoch);
            }
        }

        // Game thread: makes comment the owned comment and queues it as type. Nothing is sent when input or
        // the connection changed since the speaker was chosen. A refused or unsent request retires the comment and
        // is never resent or given to another speaker. True when the request was queued.
        bool dispatch(const std::shared_ptr<Comment>& comment, const char* type) {
            if (inputGeneration.load() != comment->input || ServerSocket::get().connectionEpoch() != comment->connection) {
                return false;
            }
            pending.store(comment);
            nlohmann::json body = {{"type", type}, {"chain_id", comment->chain},
                {"playthrough_id", comment->session.playthroughId}, {"session_id", comment->session.sessionId},
                {"gamets", comment->gamets}, {"gametm", comment->gametm}, {"speaker_rid", comment->rid},
                {"speaker_character_id", comment->character}};
            if (!ApiClient::get().post(REQUEST_PATH, std::move(body), [comment](const ApiResponse& response) {
                    if (response.status != 202) {
                        retire(comment, !response.withdrawn && response.status == 0);
                    }
                }, comment->session.localEpoch, [comment]() { return current(comment); })) {
                retire(comment, false);
                return false;
            }
            return true;
        }
    }

    // Called from input and lifecycle edges before ordinary dialogue or capture can begin.
    void DialogueRequests::invalidateCompanionComment() {
        ++inputGeneration;
        if (const auto comment = pending.load()) {
            retire(comment, true);
        }
    }

    // Only reads the slot; a stale owner is still retired by its own checks, not here.
    bool DialogueRequests::companionCommentPending() {
        return pending.load() != nullptr;
    }

    // Samples only during the verified player update. Settling an encounter consumes it even
    // when no eligible follower remains or other work has priority.
    void DialogueRequests::pollCompanionComment(RE::PlayerCharacter& player, bool argTrackPostCombat) {
        const auto epoch = LoadEpoch::ready();
        const auto now = Clock::now();
        const auto input = inputGeneration.load();
        const auto connection = ServerSocket::get().connectionEpoch();
        const auto cell = player.GetParentCell();
        if (encounter.epoch != epoch) {
            encounter = {};
            encounter.epoch = epoch;
            encounter.cell = cell;
            invalidateCompanionComment();
            return;
        }
        if (encounter.cell != cell) {
            // Keep earlier participants across adjacent cells, but retire a line pinned to the old scene.
            encounter.cell = cell;
            encounter.quietSince.reset();
            invalidateCompanionComment();
            return;
        }

        const bool playerBusy = fighting(player);
        if (const auto comment = pending.load()) {
            const auto request = comment->validationRequested.load();
            if (playerBusy || !current(comment)) {
                retire(comment, true);
            } else if (request != comment->validationPassed.load()) {
                // The speech worker asks this qualified update, not a generic SKSE task, to read live actors.
                if (PushToTalk::inputBlocked() || !actorsCurrent(*comment, player) ||
                    SpeakerManager::get().busyForCompanionComment() || NarratorDialogue::hasPendingReply()) {
                    retire(comment, true);
                } else {
                    comment->validationPassed.store(request);
                }
            }
        }
        if (!argTrackPostCombat) {
            // Drop any half-observed encounter so it cannot hold the slot or settle later; the owned comment stays.
            encounter.tracking = false;
            encounter.companions.clear();
            encounter.quietSince.reset();
        }
        if (!epoch || !cell || now < encounter.nextSample) {
            return;
        }
        encounter.nextSample = now + SAMPLE_INTERVAL;
        if (const auto comment = pending.load(); comment && (!actorsCurrent(*comment, player) ||
            SpeakerManager::get().busyForCompanionComment() || NarratorDialogue::hasPendingReply())) {
            retire(comment, true);
        }
        if (!argTrackPostCombat) {
            return;
        }
        if (encounter.suppressed) {
            if (!playerBusy) {
                encounter.suppressed = false;
            }
            return;
        }
        if (playerBusy && !encounter.tracking) {
            encounter.tracking = true;
            encounter.companions.clear();
        }
        if (!encounter.tracking) {
            return;
        }
        auto* process = RE::ProcessLists::GetSingleton();
        if (!process || process->highActorHandles.size() > MAX_ACTORS_SCANNED) {
            // An incomplete census cannot prove that everyone stopped fighting.
            encounter.suppressed = true;
            encounter.tracking = false;
            encounter.quietSince.reset();
            return;
        }
        bool busy = playerBusy;
        const auto playerTarget = player.GetActorRuntimeData().currentCombatTarget;
        const RE::ActorHandle playerHandle(&player);
        for (const auto& handle : process->highActorHandles) {
            const auto actor = handle.get();
            if (!actor || !nearbyCompanion(player, *actor) || !fighting(*actor)) {
                continue;
            }
            if (std::find(encounter.companions.begin(), encounter.companions.end(), handle) == encounter.companions.end()) {
                // Start from the player's enemy. Other enemies must be targeting the player or
                // one of the teammates already known to be fighting in this encounter.
                const auto targetHandle = actor->GetActorRuntimeData().currentCombatTarget;
                const auto target = targetHandle.get();
                const auto enemyTarget = target ? target->GetActorRuntimeData().currentCombatTarget : RE::ActorHandle{};
                if (!target || (targetHandle != playerTarget && enemyTarget != playerHandle &&
                    std::find(encounter.companions.begin(), encounter.companions.end(), enemyTarget) == encounter.companions.end())) {
                    continue;
                }
                if (encounter.companions.size() == MAX_COMPANIONS) {
                    encounter.suppressed = true;
                    encounter.tracking = false;
                    encounter.quietSince.reset();
                    return;
                }
                encounter.companions.push_back(handle);
            }
        }
        for (const auto& handle : encounter.companions) {
            const auto actor = handle.get();
            if (!actor) {
                encounter.suppressed = true;
                encounter.tracking = false;
                encounter.quietSince.reset();
                return;
            }
            if (fighting(*actor)) {
                busy = true;
            }
        }
        if (busy) {
            encounter.quietSince.reset();
            return;
        }
        if (!encounter.quietSince) {
            encounter.quietSince = now;
            return;
        }
        if (now - *encounter.quietSince < QUIET_TIME) {
            return;
        }

        encounter.tracking = false;
        encounter.quietSince.reset();
        auto companions = std::move(encounter.companions);
        const auto session = LoadEpoch::sessionOf(epoch);
        auto& ptt = PushToTalk::get();
        {
            std::lock_guard lock(ptt.mutex);
            if (ptt.queuedPress || ptt.pending || ptt.transcript || ptt.heldTake || ptt.activeTake) {
                return;
            }
        }
        if (!session || pending.load() || PushToTalk::inputBlocked() || SpeakerManager::get().busyForCompanionComment() ||
            NarratorDialogue::hasPendingReply() || ServerSocket::get().clientId().empty()) {
            return;
        }

        RE::ActorHandle selected;
        RE::FormID selectedId = 0;
        std::optional<Agent> selectedAgent;
        float nearest = std::numeric_limits<float>::max();
        for (const auto& handle : companions) {
            const auto actor = handle.get();
            if (!actor || !nearbyCompanion(player, *actor)) {
                continue;
            }
            const auto id = actor->GetFormID();
            auto agent = AgentRegistry::get().find(ReferenceResolver::toRid(id));
            if (!agent || !agent->active || agent->state != Agent::State::MANAGED ||
                agent->characterId <= 0 || agent->sessionId != session->sessionId) {
                continue;
            }
            const auto distance = actor->GetPosition().GetSquaredDistance(player.GetPosition());
            if (distance < nearest || (distance == nearest && id < selectedId)) {
                nearest = distance;
                selected = handle;
                selectedId = id;
                selectedAgent = std::move(agent);
            }
        }
        if (!selectedAgent) {
            return;
        }

        const auto comment = std::make_shared<Comment>();
        comment->session = *session;
        comment->speaker = selected;
        comment->companions = std::move(companions);
        comment->rid = selectedAgent->rid;
        comment->character = selectedAgent->characterId;
        comment->chain = Uuid::random();
        comment->gamets = SaveState::currentGamets();
        comment->gametm = ContextEvents::currentGametm();
        comment->input = input;
        comment->connection = connection;
        comment->expires = now + START_TIMEOUT;
        if (dispatch(comment, "dialogue.companion_comment")) {
            spdlog::info("companion_comment_selected chain_id={} rid={} character_id={}", comment->chain, comment->rid, comment->character);
        }
    }

    // Chooses one speaker for the occurrence the narrator handed over and queues its single request. Every
    // refusal is logged and ends the occurrence; the companion comment keeps the slot while it holds it.
    bool DialogueRequests::requestNpcBored(const LoadSession& argSession, const std::string& argOccurrenceId) {
        const auto skip = [&argOccurrenceId](const char* reason) {
            spdlog::info("npc_bored_skipped chain_id={} reason={}", argOccurrenceId, reason);
            return false;
        };
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!ActorCondition::onMainThread() || !player) {
            return skip("not_game_thread");
        }
        // The occurrence UUID is the chain on the wire; Uuid::random() writes 36 characters.
        if (argOccurrenceId.empty() || argOccurrenceId.size() > 64) {
            return skip("bad_occurrence");
        }
        if (argOccurrenceId == lastIdleOccurrence) {
            return skip("duplicate");
        }
        lastIdleOccurrence = argOccurrenceId;
        const auto epoch = LoadEpoch::ready();
        if (!epoch || argSession.localEpoch != epoch || !LoadEpoch::matches(argSession)) {
            return skip("session_changed");
        }

        // Same priority rules as a companion comment: any speech, capture, narrator reply or owned comment wins.
        auto& ptt = PushToTalk::get();
        {
            std::lock_guard lock(ptt.mutex);
            if (ptt.queuedPress || ptt.pending || ptt.transcript || ptt.heldTake || ptt.activeTake) {
                return skip("push_to_talk");
            }
        }
        if (pending.load() || encounter.tracking) {
            return skip("comment_owned");
        }
        if (fighting(*player) || PushToTalk::inputBlocked() || SpeakerManager::get().busyForCompanionComment() ||
            NarratorDialogue::hasPendingReply() || ServerSocket::get().clientId().empty()) {
            return skip("busy");
        }

        // The nearest eligible NPC that is not fighting; equal distances go to the lower form ID.
        auto* process = RE::ProcessLists::GetSingleton();
        if (!process || process->highActorHandles.size() > MAX_ACTORS_SCANNED) {
            return skip("actor_census");
        }
        std::optional<SpeechCandidate> selected;
        for (const auto& handle : process->highActorHandles) {
            const auto actor = handle.get();
            auto candidate = actor && !fighting(*actor) ? idleSpeaker(actor.get(), argSession) : std::nullopt;
            if (candidate && (!selected || candidate->distance < selected->distance ||
                (candidate->distance == selected->distance && candidate->formId < selected->formId))) {
                selected = std::move(candidate);
            }
        }
        if (!selected) {
            return skip("no_speaker");
        }

        const auto comment = std::make_shared<Comment>();
        comment->idle = true;
        comment->session = argSession;
        comment->speaker = selected->handle;
        comment->rid = ReferenceResolver::toRid(selected->formId);
        comment->character = selected->characterId;
        comment->registration = selected->registration;
        comment->chain = argOccurrenceId;
        comment->gamets = SaveState::currentGamets();
        comment->gametm = ContextEvents::currentGametm();
        comment->input = inputGeneration.load();
        comment->connection = ServerSocket::get().connectionEpoch();
        comment->expires = Clock::now() + START_TIMEOUT;
        if (!dispatch(comment, "dialogue.npc_bored")) {
            return skip("not_queued");
        }
        spdlog::info("npc_bored_selected chain_id={} rid={} character_id={}", comment->chain, comment->rid, comment->character);
        return true;
    }

    // Matches one result against the pinned encounter before ordinary dialogue can see it.
    bool DialogueRequests::bindCompanionComment(SpeechLine& line, const nlohmann::json& result) {
        const auto comment = pending.load();
        const auto character = result.find("speaker_character_id");
        if (!comment || !current(comment) || line.chainId != comment->chain ||
            ReferenceResolver::toRid(line.speakerId) != comment->rid || character == result.end() ||
            !character->is_number_integer() || *character != comment->character ||
            comment->claimed.exchange(true)) {
            return false;
        }
        // Comments use their encounter witness rather than a book-reading chain.
        line.readingPassage = false;
        line.commentSpeaker = comment->speaker;
        line.commentCurrent = [comment]() { return current(comment); };
        line.commentActorsCurrent = [comment]() {
            // Only the existing speech worker waits; the player update never blocks for speech.
            const auto ticket = ++comment->validationRequested;
            const auto deadline = Clock::now() + std::chrono::milliseconds(350);
            while (current(comment) && Clock::now() < deadline) {
                if (comment->validationPassed.load() == ticket) {
                    return true;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return false;
        };
        line.commentStarted = [comment]() { comment->started = true; };
        const auto report = std::move(line.onEnded);
        line.onEnded = [comment, report](SpeechOutcome outcome) {
            if (comment->settled.exchange(true)) {
                return;
            }
            retire(comment, false);
            if (report) {
                report(outcome);
            }
        };
        return true;
    }
}
