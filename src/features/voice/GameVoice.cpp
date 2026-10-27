// Native voiced replies inside the game: the start, state-check and ending tasks of
// GameVoice, the fences re-checked before and during playback, and the bounded list
// of endings kept when their game-thread task could not be queued.

#include "features/voice/GameVoice.h"

#include "chat.h"
#include "core/DisplayText.h"
#include "skyrim/ActorTargeting.h"
#include "skyrim/SkseTasks.h"

#include <utility>

namespace {
    // Flags 0x1A with priority 128 follow publicly documented usage of
    // BuildSoundDataFromFile; neither is verified in game (see docs/s7-voice.md).
    constexpr std::uint32_t VOICE_SOUND_FLAGS = 0x1A;
    constexpr std::uint32_t VOICE_SOUND_PRIORITY = 128;
    // No observed playback within this long after Play() is not_spoken.
    constexpr auto          VOICE_STARTUP_LIMIT = std::chrono::milliseconds(3000);
    // Playback longer than the file's duration plus this is not_spoken.
    constexpr auto          VOICE_DURATION_SLACK = std::chrono::milliseconds(5000);
}

namespace chim {
    GameVoice::GameVoice(GameState& argState, GameContext& argContext, Log& argLog, void (*argRunDeferred)()) :
        memberState(argState), memberContext(argContext), memberLog(argLog), memberRunDeferred(argRunDeferred) {
        // Nothing runs until the voice worker schedules its first task through engine().
    }

    // Game thread: the load state and blocking menus come first, then the context and
    // turn fences, chat ownership, and finally the exact target's identity, state and reach.
    const char* GameVoice::fenceFailure(const VoiceJob& argJob, RE::Actor** argActor) {
        if (!memberState.gameLoaded() || GameState::menusBlock()) {
            return "context_changed";
        }
        // The same menus that close the chat panel (its own focus menu is not
        // one of them) stop every voice, chat or not.
        if (GameState::blockingMenuOpen()) {
            return "cancelled";
        }
        if (!memberContext.voiceCurrent(argJob.fences.contextRevision, argJob.fences.turnRevision)) {
            return memberContext.isCurrent(argJob.fences.contextRevision) ? "cancelled" : "context_changed";
        }
        // An unbound chat panel owns no turn, so a chat voice fails closed.
        if (isChatTurn(argJob.fences.turnId) && (!memberTurnOwner || !memberTurnOwner->ownsVoice(argJob.fences.turnId, argJob.rid))) {
            return "cancelled";
        }
        auto* form = RE::TESForm::LookupByID(argJob.rid);
        auto* actor = form ? form->As<RE::Actor>() : nullptr;
        if (!actor) {
            return "target_unavailable";
        }
        ReferenceProvenance current;
        if (ActorTargeting::referenceProvenance(actor, current) != nullptr || DisplayText::asciiLower(current.plugin) != DisplayText::asciiLower(argJob.provenance.plugin) ||
            current.localFormId != argJob.provenance.localFormId) {
            return "target_unavailable";
        }
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (actor->IsDead() || actor->IsDisabled() || actor->IsDeleted() || !actor->Is3DLoaded() || !player || actor == player ||
            ActorTargeting::targetReach(player, actor) < 0.0f) {
            return "target_unavailable";
        }
        if (argActor) {
            *argActor = actor;
        }
        return nullptr;
    }

    // Any thread: one log line naming the ticket's speech and turn.
    void GameVoice::logVoice(const char* argEvent, const VoiceTicket& argTicket, const std::string& argExtra) {
        const auto& job = argTicket.job();
        memberLog.write(argEvent, "speech_id=" + job.speech.speechId + " turn_id=" + job.fences.turnId + argExtra);
    }

    // Game thread: retain capture inhibition when the engine cannot acknowledge a successful, non-playing stop.
    // Invalid handles are not queried for playback and cannot clear an uncertain output lifetime.
    // Validity before Stop decides only whether an unconfirmed stop is reported to the chat panel.
    void GameVoice::stopHandle(RE::BSSoundHandle& handle, const std::shared_ptr<VoiceTicket>& ticket) {
        const bool validBefore = handle.IsValid();
        const bool stopped = handle.Stop();
        const bool valid = handle.IsValid();
        ticket->observeOutputStop(stopped, valid, valid && handle.IsPlaying(), validBefore);
    }

    // Game thread: stops the handle first, then settles the ticket (logged only by the
    // settlement that won) and releases the context's voice turn.
    void GameVoice::endActive(const char* argReason) {
        auto& voice = *memberActiveVoice;
        stopHandle(voice.handle, voice.ticket);
        if (voice.ticket->finish(false, argReason)) {
            logVoice("voice_stopped", *voice.ticket, " reason=" + voice.ticket->reason());
        }
        memberContext.endVoice(voice.ticket->job().fences.turnRevision);
        memberActiveVoice.reset();
    }

    // Game thread: ends a settled, cancelled or no longer valid voice, then classifies the
    // handle's state with classifyVoice and settles the ticket once playback has ended.
    void GameVoice::step() {
        if (!memberActiveVoice) {
            return;
        }
        auto& voice = *memberActiveVoice;
        if (voice.ticket->ended()) {
            // Settled elsewhere (forced by the worker after a timeout): stop it now.
            endActive("playback_failed");
            return;
        }
        std::string reason = voice.ticket->cancelReason();
        if (reason.empty()) {
            if (const char* fence = fenceFailure(voice.ticket->job(), nullptr)) {
                reason = fence;
            }
        }
        if (!reason.empty()) {
            endActive(reason.c_str());
            return;
        }
        const auto       now = std::chrono::steady_clock::now();
        VoiceObservation observation;
        observation.valid = voice.handle.IsValid();
        observation.playing = observation.valid && voice.handle.IsPlaying();
        observation.observedBefore = voice.ticket->playingObserved();
        observation.sinceStart = std::chrono::duration_cast<std::chrono::milliseconds>(now - voice.started);
        observation.startupLimit = VOICE_STARTUP_LIMIT;
        observation.pastDeadline = now >= voice.ticket->job().deadline || observation.sinceStart > voice.ticket->duration() + VOICE_DURATION_SLACK;
        if (observation.playing) {
            if (!observation.observedBefore) {
                voice.firstPlaying = now;
            }
            voice.lastPlaying = now;
        }
        if (observation.observedBefore || observation.playing) {
            observation.playedFor = std::chrono::duration_cast<std::chrono::milliseconds>(voice.lastPlaying - voice.firstPlaying);
        }
        observation.duration = voice.ticket->duration();
        bool        nowObserved = false;
        std::string why;
        switch (classifyVoice(observation, nowObserved, why)) {
        case VoiceStep::CONTINUE:
            if (nowObserved) {
                voice.ticket->markPlaying();
                logVoice("voice_playing", *voice.ticket);
                if (memberTurnOwner) {
                    memberTurnOwner->voiceStarted(voice.ticket->job().fences.turnId);
                }
            }
            return;
        case VoiceStep::SPOKEN:
            // Ended on its own after covering its duration: never stopped by us.
            // A concurrent cancel or forced finish can still make it not_spoken,
            // so completion is logged only for the settlement that was spoken.
            if (voice.ticket->finish(true, {})) {
                if (voice.ticket->spoken()) {
                    logVoice("voice_completed", *voice.ticket, " played_ms=" + std::to_string(observation.playedFor.count()));
                } else {
                    logVoice("voice_stopped", *voice.ticket, " reason=" + voice.ticket->reason());
                }
            }
            if (!voice.ticket->job().progressive || !voice.ticket->spoken()) {
                memberContext.endVoice(voice.ticket->job().fences.turnRevision);
            }
            memberActiveVoice.reset();
            return;
        default:
            if (observation.observedBefore) {
                logVoice("voice_playback_rejected", *voice.ticket,
                    " played_ms=" + std::to_string(observation.playedFor.count()) + " duration_ms=" + std::to_string(observation.duration.count()));
            }
            endActive(why.c_str());
            return;
        }
    }

    // Game thread. The incoming ticket is validated and claimed before the active
    // voice is touched, so a late start task of the same or an older ticket never
    // stops a newer voice.
    void GameVoice::startTicket(const std::shared_ptr<VoiceTicket>& argTicket) {
        if (memberActiveVoice && memberActiveVoice->ticket == argTicket) {
            return;
        }
        if (memberActiveVoice && memberActiveVoice->ticket->sequence() > argTicket->sequence()) {
            argTicket->finish(false, "cancelled");
            logVoice("voice_not_started", *argTicket, " reason=" + argTicket->reason() + " superseded=1");
            return;
        }
        if (!argTicket->claimStart()) {
            // Cancelled (or settled by the worker) before this task ran: never plays.
            argTicket->finish(false, "cancelled");
            return;
        }
        const auto fail = [&](const char* argReason) {
            argTicket->finish(false, argReason);
            logVoice("voice_not_started", *argTicket, " reason=" + argTicket->reason());
        };
        RE::Actor* actor = nullptr;
        if (const char* fence = fenceFailure(argTicket->job(), &actor)) {
            fail(fence);
            return;
        }
        // A legitimate newer job: at most one active voice, so the older one is
        // settled (if it already ended) or stopped here.
        step();
        if (memberActiveVoice) {
            memberActiveVoice->ticket->cancel("cancelled");
            endActive("cancelled");
        }
        auto* node = actor->Get3D();
        auto* audio = RE::BSAudioManager::GetSingleton();
        if (!node) {
            fail("target_unavailable");
            return;
        }
        if (!audio) {
            fail("playback_failed");
            return;
        }
        RE::BSResource::ID resource;
        resource.GenerateFromPath(argTicket->resourcePath().c_str());
        RE::BSSoundHandle handle;
        audio->BuildSoundDataFromFile(handle, resource, VOICE_SOUND_FLAGS, VOICE_SOUND_PRIORITY);
        if (!handle.IsValid()) {
            fail("playback_failed");
            return;
        }
        handle.SetPosition(actor->GetPosition());
        handle.SetObjectToFollow(node);
        // Last check before Play: a cancellation or forced settle from another
        // thread, or a context change (disconnect, new turn, cancel) while the
        // sound was built, means it never plays.
        if (!argTicket->cancelReason().empty() || argTicket->ended()) {
            stopHandle(handle, argTicket);
            fail("cancelled");
            return;
        }
        if (const char* fence = fenceFailure(argTicket->job(), nullptr)) {
            stopHandle(handle, argTicket);
            fail(fence);
            return;
        }
        argTicket->markPlayAttempted();
        if (!handle.Play()) {
            stopHandle(handle, argTicket);
            fail("playback_failed");
            return;
        }
        memberActiveVoice = ActiveVoice{ argTicket, handle, std::chrono::steady_clock::now() };
        logVoice("voice_started", *argTicket);
        // One immediate check applies a cancellation or context change that raced
        // Play(), not only on the next scheduled check.
        step();
    }

    // Game thread: the Main Menu and loading screens count as a context change; every
    // other blocking menu as a cancellation.
    void GameVoice::onMenu(std::string_view argMenu, bool argOpening) {
        if (!argOpening || !memberActiveVoice || !GameState::isBlockingMenu(argMenu)) {
            return;
        }
        const char* reason = (argMenu == RE::MainMenu::MENU_NAME || argMenu == RE::LoadingMenu::MENU_NAME) ? "context_changed" : "cancelled";
        memberActiveVoice->ticket->cancel(reason);
        endActive(reason);
    }

    // Game thread: queued voices of the turn are cancelled on the worker, and an active
    // one is stopped here.
    void GameVoice::stopTurn(const std::string& argTurnId, const char* argReason) {
        if (memberPlayer) {
            memberPlayer->cancelTurn(argTurnId, argReason);
        }
        if (memberActiveVoice && memberActiveVoice->ticket->job().fences.turnId == argTurnId) {
            memberActiveVoice->ticket->cancel(argReason);
            endActive(argReason);
        }
    }

    // Game thread: the voice worker finished with this ticket (reported, or
    // reporting gave up). Stops its handle if it is still the active voice,
    // releases its voice turn and updates the chat panel only while that
    // panel still owns this exact turn, so a newer turn or session is kept.
    // An unconfirmed stop of this ticket's sound is reported as STOP_UNCERTAIN, never as spoken.
    void GameVoice::settleEnded(const std::shared_ptr<VoiceTicket>& argTicket) {
        const auto& fences = argTicket->job().fences;
        if (memberActiveVoice && memberActiveVoice->ticket == argTicket) {
            // Settled off the game thread (forced): stop the handle now.
            step();
        }
        // Per-line cleanup must not release the turn between progressive lines.
        // The sequence owner sends a separate final ending, including on failure.
        if (argTicket->job().progressive) {
            return;
        }
        if (!memberActiveVoice || memberActiveVoice->ticket != argTicket) {
            memberContext.endVoice(fences.turnRevision);
        }
        if (memberTurnOwner) {
            // Every stop of this ticket's handle ran before this point (endActive and startTicket
            // stop before settling; step() above stops a forced settle), so the flag is final here.
            const bool spoken = argTicket->sequenceResult().value_or(argTicket->spoken());
            if (argTicket->stopUncertain()) {
                memberTurnOwner->voiceEnded(fences.turnId, VoiceEnding::STOP_UNCERTAIN, argTicket->reason());
            } else if (spoken) {
                memberTurnOwner->voiceEnded(fences.turnId, VoiceEnding::SPOKEN, std::string());
            } else {
                memberTurnOwner->voiceEnded(fences.turnId, VoiceEnding::NOT_SPOKEN, argTicket->reason());
            }
        }
    }

    // Any thread (voice worker or request dispatch): keeps an ended ticket for
    // applyDeferredEnds() after its task could not be queued. When the
    // array is full the oldest is dropped and logged; the newest endings are
    // the ones a live chat panel or voice turn can still be waiting for.
    void GameVoice::deferEnd(const std::shared_ptr<VoiceTicket>& argTicket) {
        bool dropped = false;
        {
            std::lock_guard lock(memberDeferredMutex);
            if (memberDeferredCount == MAX_DEFERRED_VOICE_ENDS) {
                // Losing a cleanup acknowledgement cannot make automatic capture look safe.
                // It is never reported to the chat panel, so only the hold is marked.
                memberDeferredEnds[0]->observeOutputStop(false, false, false, false);
                std::move(memberDeferredEnds.begin() + 1, memberDeferredEnds.end(), memberDeferredEnds.begin());
                --memberDeferredCount;
                dropped = true;
            }
            memberDeferredEnds[memberDeferredCount++] = argTicket;
            memberEndsDeferred = true;
        }
        SkseTasks::reportEnqueueFailure(dropped ? "voice_ended_oldest_dropped" : "voice_ended");
    }

    // Game thread: the tickets are moved out under the lock and settled after it is
    // released, in the order their ending tasks would have run.
    void GameVoice::applyDeferredEnds() {
        if (memberEndsDeferred.exchange(false)) {
            std::array<std::shared_ptr<VoiceTicket>, MAX_DEFERRED_VOICE_ENDS> ended;
            std::size_t                                                    count = 0;
            {
                std::lock_guard lock(memberDeferredMutex);
                count = memberDeferredCount;
                for (std::size_t i = 0; i < count; ++i) {
                    ended[i] = std::move(memberDeferredEnds[i]);
                }
                memberDeferredCount = 0;
            }
            for (std::size_t i = 0; i < count; ++i) {
                logVoice("voice_end_recovered", *ended[i]);
                settleEnded(ended[i]);
            }
        }
    }

    // Voice worker: the start task captures the process-lifetime engine and the ticket.
    bool GameVoice::Engine::start(const std::shared_ptr<VoiceTicket>& argTicket) {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return false;
        }
        try {
            tasks->AddTask([this, argTicket]() { memberOwner.startTicket(argTicket); });
        } catch (...) {
            // The worker settles the ticket as playback_failed.
            SkseTasks::reportEnqueueFailure("voice_start");
            return false;
        }
        return true;
    }

    // Voice worker: the queued flag keeps at most one state check outstanding.
    void GameVoice::Engine::poll() {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks || memberOwner.memberPollQueued.exchange(true)) {
            return;
        }
        try {
            tasks->AddTask([this]() {
                memberOwner.memberPollQueued = false;
                memberOwner.step();
            });
        } catch (...) {
            // The worker polls again after VOICE_POLL_INTERVAL; past the job's
            // deadline or a cancellation's grace period it settles the ticket itself.
            memberOwner.memberPollQueued = false;
            SkseTasks::reportEnqueueFailure("voice_poll");
        }
    }

    // Voice worker or request dispatch: the ending task first runs the plugin's recovery
    // step, so earlier endings that could not be queued settle before this one.
    void GameVoice::Engine::ended(const std::shared_ptr<VoiceTicket>& argTicket) {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberOwner.deferEnd(argTicket);
            return;
        }
        try {
            tasks->AddTask([this, argTicket]() {
                // Earlier endings that could not be queued settle first, in order.
                memberOwner.memberRunDeferred();
                memberOwner.settleEnded(argTicket);
            });
        } catch (...) {
            memberOwner.deferEnd(argTicket);
        }
    }
}
