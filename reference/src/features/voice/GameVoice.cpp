// Native voiced replies inside the game: the start, state-check and ending tasks of
// GameVoice, the fences re-checked before and during playback, and the bounded list
// of endings kept when their game-thread task could not be queued.

#include "features/voice/GameVoice.h"

#include "chat.h"
#include "core/DisplayText.h"
#include "skyrim/ActorTargeting.h"
#include "skyrim/SkseTasks.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
    // No observed playback within this long after Play() is not_spoken.
    constexpr auto          VOICE_STARTUP_LIMIT = std::chrono::milliseconds(3000);
    // Playback longer than the file's duration plus this is not_spoken.
    constexpr auto          VOICE_DURATION_SLACK = std::chrono::milliseconds(5000);
}

namespace chim {
    // Move the validated buffer once; its address remains stable until DestroyVoice returns.
    GameVoice::Playback::Playback(std::string argBytes) : bytes(std::move(argBytes)) {}

    // Release the audio reader before either the callback or its buffer can be destroyed.
    GameVoice::Playback::~Playback() { destroy(); }

    // Source voices have no incoming sends. DestroyVoice synchronously stops their reads/callbacks.
    void GameVoice::Playback::destroy() noexcept {
        if (source) {
            source->DestroyVoice();
            source = nullptr;
        }
    }

    // This process-lifetime owner creates one endpoint. Failed initialization releases partial
    // resources, so a later line can try again without accumulating voices or device threads.
    HRESULT GameVoice::prepareAudio() {
        if (memberMaster) {
            return S_OK;
        }
        auto result = XAudio2Create(&memberAudio, 0, XAUDIO2_DEFAULT_PROCESSOR);
        if (SUCCEEDED(result)) {
            result = memberAudio->CreateMasteringVoice(&memberMaster);
        }
        if (SUCCEEDED(result)) {
            XAUDIO2_VOICE_DETAILS details{};
            memberMaster->GetVoiceDetails(&details);
            memberChannels = details.InputChannels;
            DWORD mask = 0;
            result = memberMaster->GetChannelMask(&mask);
            if (SUCCEEDED(result) && memberChannels > 0 && memberChannels <= 8) {
                result = X3DAudioInitialize(mask, X3DAUDIO_SPEED_OF_SOUND, memberSpatial);
                if (SUCCEEDED(result)) {
                    return S_OK;
                }
            }
            if (SUCCEEDED(result)) {
                result = E_FAIL;
            }
        }
        if (memberMaster) {
            memberMaster->DestroyVoice();
            memberMaster = nullptr;
        }
        if (memberAudio) {
            memberAudio->Release();
            memberAudio = nullptr;
        }
        return result;
    }

    // Skyrim uses Z-up; X3DAudio uses Y-up and a left-handed coordinate system. Keep
    // actor-follow and distance attenuation in the existing 50 ms game-thread check.
    HRESULT GameVoice::positionAudio(Playback& argPlayback, RE::Actor& argActor) {
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !argPlayback.source || !memberMaster) {
            return E_FAIL;
        }
        const auto source = argActor.GetPosition();
        const auto target = player->GetPosition();
        const auto heading = player->GetAngleZ();
        if (!std::isfinite(source.x) || !std::isfinite(source.y) || !std::isfinite(source.z) ||
            !std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.z) || !std::isfinite(heading)) {
            return E_FAIL;
        }
        // Preserve maintained CHIM's 100-unit position scaling and 2-unit distance curve.
        constexpr float UNITS_PER_METRE = 100.0f;
        X3DAUDIO_LISTENER listener{};
        listener.Position = { target.x / UNITS_PER_METRE, target.z / UNITS_PER_METRE, target.y / UNITS_PER_METRE };
        listener.OrientFront = { std::sin(heading), 0.0f, std::cos(heading) };
        listener.OrientTop = { 0.0f, 1.0f, 0.0f };
        X3DAUDIO_EMITTER emitter{};
        emitter.Position = { source.x / UNITS_PER_METRE, source.z / UNITS_PER_METRE, source.y / UNITS_PER_METRE };
        emitter.OrientFront = { 0.0f, 0.0f, 1.0f };
        emitter.OrientTop = { 0.0f, 1.0f, 0.0f };
        emitter.ChannelCount = 1;
        emitter.CurveDistanceScaler = 2.0f;
        std::array<float, 8> matrix{};
        X3DAUDIO_DSP_SETTINGS settings{};
        settings.SrcChannelCount = 1;
        settings.DstChannelCount = memberChannels;
        settings.pMatrixCoefficients = matrix.data();
        X3DAudioCalculate(memberSpatial, &listener, &emitter, X3DAUDIO_CALCULATE_MATRIX, &settings);
        auto result = argPlayback.source->SetOutputMatrix(memberMaster, 1, memberChannels, matrix.data());
        if (FAILED(result)) {
            return result;
        }
        // Keep Skyrim's dialogue volume/mute controls even though the samples bypass its
        // file loader. This interface has no overloaded virtual slots or face-state writes.
        const auto* defaults = RE::BGSDefaultObjectManager::GetSingleton();
        auto* category = defaults ? defaults->GetObject<RE::BGSSoundCategory>(RE::DEFAULT_OBJECT::kDialogueVoiceCategory) : nullptr;
        if (!category) {
            return E_FAIL;
        }
        const float volume = static_cast<RE::BSISoundCategory*>(category)->GetCategoryVolume();
        return std::isfinite(volume) ? argPlayback.source->SetVolume(std::clamp(volume, 0.0f, 1.0f)) : E_FAIL;
    }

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

    // Game thread: destroy the source before acknowledging the end of its capture reservation.
    // No callback or buffer read can outlive DestroyVoice; native faults are not contained here.
    void GameVoice::stopHandle(Playback& handle, const std::shared_ptr<VoiceTicket>& ticket) noexcept {
        try {
            const bool validBefore = handle.source != nullptr;
            handle.destroy();
            // Destruction, unlike Stop alone, acknowledges that no audio reader remains.
            ticket->observeOutputStop(true, true, false, validBefore);
        } catch (...) {
            ticket->observeOutputStop(false, true, true, true);
        }
    }

    // Game thread: stops the handle first (only once per voice) and ends its BFA line,
    // then settles the ticket and releases the context's voice turn and the active slot.
    // The log line (written only by the settlement that won) comes last, so a failed log
    // write never leaves a stopped voice active.
    void GameVoice::endActive(const char* argReason) {
        const auto ticket = memberActiveVoice->ticket;
        if (!memberActiveVoice->stopped) {
            stopHandle(*memberActiveVoice->handle, ticket);
            memberActiveVoice->stopped = true;
        }
        FacialAnimation::end(memberActiveVoice->facial, false);
        const bool settled = ticket->finish(false, argReason);
        memberContext.endVoice(ticket->job().fences.turnRevision);
        memberActiveVoice.reset();
        if (settled) {
            logVoice("voice_stopped", *ticket, " reason=" + ticket->reason());
        }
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
        RE::Actor* actor = nullptr;
        std::string reason = voice.ticket->cancelReason();
        if (reason.empty()) {
            if (const char* fence = fenceFailure(voice.ticket->job(), &actor)) {
                reason = fence;
            }
        }
        if (!reason.empty()) {
            endActive(reason.c_str());
            return;
        }
        const auto       now = std::chrono::steady_clock::now();
        XAUDIO2_VOICE_STATE state{};
        if (voice.handle->source) {
            voice.handle->source->GetState(&state);
        }
        const auto error = voice.handle->error.load();
        if (FAILED(error)) {
            logVoice("voice_backend_error", *voice.ticket, " stage=processing hresult=" + std::to_string(error));
            endActive("playback_failed");
            return;
        }
        const auto frameCount = voice.handle->format.dataBytes / 2;
        const auto playedFrames = (std::min)(state.SamplesPlayed, static_cast<UINT64>(frameCount));
        // Match parseWav's ceiling, including a complete clip shorter than one millisecond.
        const auto playedMs =
            (playedFrames * 1000 + voice.handle->format.sampleRate - 1) / voice.handle->format.sampleRate;
        VoiceObservation observation;
        observation.valid = voice.handle->source != nullptr && SUCCEEDED(error);
        observation.playing = observation.valid && state.BuffersQueued > 0 && playedFrames > 0;
        observation.observedBefore = voice.ticket->playingObserved() || (observation.valid && playedFrames > 0);
        observation.sinceStart = std::chrono::duration_cast<std::chrono::milliseconds>(now - voice.started);
        observation.startupLimit = VOICE_STARTUP_LIMIT;
        observation.pastDeadline = now >= voice.ticket->job().deadline || observation.sinceStart > voice.ticket->duration() + VOICE_DURATION_SLACK ||
            (state.BuffersQueued == 0 && playedFrames < frameCount);
        observation.playedFor = std::chrono::milliseconds(playedMs);
        if (observation.valid && playedFrames > 0 && !voice.ticket->playingObserved()) {
            voice.ticket->markPlaying();
            logVoice("voice_playing", *voice.ticket, " backend=xaudio2");
            if (memberTurnOwner) {
                memberTurnOwner->voiceStarted(voice.ticket->job().fences.turnId);
            }
        }
        if (observation.playing) {
            const auto positioned = positionAudio(*voice.handle, *actor);
            if (FAILED(positioned)) {
                logVoice("voice_backend_error", *voice.ticket, " stage=position hresult=" + std::to_string(positioned));
                endActive("playback_failed");
                return;
            }
        }
        observation.duration = voice.ticket->duration();
        bool        nowObserved = false;
        std::string why;
        switch (classifyVoice(observation, nowObserved, why)) {
        case VoiceStep::CONTINUE:
            if (observation.playing) {
                followFacial(voice, static_cast<double>(playedFrames) / voice.handle->format.sampleRate);
            }
            return;
        case VoiceStep::SPOKEN: {
            // Ended on its own after covering its duration: never stopped by us.
            // A concurrent cancel or forced finish can still make it not_spoken,
            // so completion is logged only for the settlement that was spoken.
            // As in endActive(), the slot is released before the log line.
            const auto ticket = voice.ticket;
            voice.stopped = true;
            FacialAnimation::end(voice.facial, true);
            const bool settled = ticket->finish(true, {});
            if (!ticket->job().progressive || !ticket->spoken()) {
                memberContext.endVoice(ticket->job().fences.turnRevision);
            }
            memberActiveVoice.reset();
            if (settled) {
                if (ticket->spoken()) {
                    logVoice("voice_completed", *ticket, " played_ms=" + std::to_string(observation.playedFor.count()));
                } else {
                    logVoice("voice_stopped", *ticket, " reason=" + ticket->reason());
                }
            }
            return;
        }
        default:
            logVoice("voice_playback_rejected", *voice.ticket,
                " played_ms=" + std::to_string(playedMs) + " queued=" + std::to_string(state.BuffersQueued) +
                " hresult=" + std::to_string(error) + " duration_ms=" + std::to_string(observation.duration.count()));
            endActive(why.c_str());
            return;
        }
    }

    // Game thread, while the voice is observed playing. Animation is proven only by BFA's
    // kStarted event; a Start or Seek result is not. Every BFA or log failure here is
    // contained, so the audio and its receipt never depend on the animation.
    void GameVoice::followFacial(ActiveVoice& argVoice, double argPlayedSeconds) noexcept {
        if (argVoice.facial.utterance == 0) {
            return;
        }
        try {
            // kStarted and a terminal event can both arrive between two checks; each newly
            // seen one is logged, so the only animation proof is never lost.
            const bool wasStarted = argVoice.facial.startedSeen;
            const bool wasTerminal = argVoice.facial.terminalSeen;
            if (FacialAnimation::observe(argVoice.facial)) {
                if (argVoice.facial.startedSeen && !wasStarted) {
                    logVoice("voice_face_started", *argVoice.ticket);
                }
                if (argVoice.facial.terminalSeen && !wasTerminal) {
                    logVoice("voice_face_released", *argVoice.ticket,
                        " event=" + std::to_string(argVoice.facial.event) + " reason=" + std::to_string(argVoice.facial.reason));
                }
            }
            // Follow the source voice's processed sample count, capped at the validated length.
            // The same audio-device clock establishes completion; wall time is only a deadline.
            const auto played = argPlayedSeconds;
            const auto length = std::chrono::duration<double>(argVoice.ticket->duration()).count();
            const bool starting = !argVoice.facial.clockStarted;
            const auto result = FacialAnimation::sync(argVoice.facial, (std::max)(0.0, (std::min)(played, length)));
            // Start was called when the clock now runs, or when a refused Start ended the line.
            if (starting && (argVoice.facial.clockStarted || argVoice.facial.utterance == 0)) {
                logVoice("voice_face_clock", *argVoice.ticket, " result=" + std::to_string(result));
            }
        } catch (...) {
            // Only a log line or the ticket's lock can throw; the line is ended with the voice as usual.
        }
    }

    // Game thread. The incoming ticket is validated and claimed before the active
    // voice is touched, so a late start task of the same or an older ticket never
    // stops a newer voice. Verified bytes are taken first, so every path releases them;
    // the source owns them through playback, and eligible BFA preparation copies them.
    void GameVoice::startTicket(const std::shared_ptr<VoiceTicket>& argTicket) {
        std::string audioBytes = argTicket->takeAudio();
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
        // settled (if it already ended) or stopped here. If that throws, only the exact
        // older voice is released (never stopped twice) before the start task fails
        // this ticket; step() never activates a voice, so no newer one can be touched.
        const auto older = memberActiveVoice ? memberActiveVoice->ticket : nullptr;
        try {
            step();
            if (memberActiveVoice) {
                memberActiveVoice->ticket->cancel("cancelled");
                endActive("cancelled");
            }
        } catch (...) {
            failVoiceTask("voice_replace_error", older);
            throw;
        }
        auto handle = std::make_unique<Playback>(std::move(audioBytes));
        if (!parseWav(handle->bytes, handle->format)) {
            fail("invalid_audio");
            return;
        }
        auto result = prepareAudio();
        if (FAILED(result)) {
            logVoice("voice_backend_error", *argTicket, " stage=device hresult=" + std::to_string(result));
            fail("playback_failed");
            return;
        }
        // Until the active slot takes ownership, this local destroys the source before its
        // bytes and callback. No generated path or loose-file launch index is involved.
        bool       handleOpen = false;
        // The BFA line until it is handed to memberActiveVoice; every failure below ends it.
        FacialLine    facial;
        std::uint32_t facialResult = FacialAnimation::RESULT_UNAVAILABLE;
        bool          facialTried = false;
        const auto stopAndFail = [&](const char* argReason) {
            handleOpen = false;
            stopHandle(*handle, argTicket);
            FacialAnimation::end(facial, false);
            fail(argReason);
        };
        try {
            WAVEFORMATEX format{};
            format.wFormatTag = WAVE_FORMAT_PCM;
            format.nChannels = 1;
            format.nSamplesPerSec = handle->format.sampleRate;
            format.wBitsPerSample = 16;
            format.nBlockAlign = 2;
            format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
            result = memberAudio->CreateSourceVoice(&handle->source, &format, 0, XAUDIO2_DEFAULT_FREQ_RATIO, handle.get());
            if (FAILED(result)) {
                logVoice("voice_backend_error", *argTicket, " stage=source hresult=" + std::to_string(result));
                fail("playback_failed");
                return;
            }
            handleOpen = true;
            XAUDIO2_BUFFER buffer{};
            buffer.AudioBytes = handle->format.dataBytes;
            buffer.pAudioData = reinterpret_cast<const BYTE*>(handle->bytes.data() + handle->format.dataOffset);
            // Deliberately no END_OF_STREAM flag: keep SamplesPlayed after the single buffer
            // drains, so short lines and delayed game-thread polls retain completion evidence.
            result = handle->source->SubmitSourceBuffer(&buffer);
            if (SUCCEEDED(result)) {
                result = positionAudio(*handle, *actor);
            }
            if (FAILED(result)) {
                logVoice("voice_backend_error", *argTicket, " stage=buffer_position hresult=" + std::to_string(result));
                stopAndFail("playback_failed");
                return;
            }
            // Last check before Play: a cancellation or forced settle from another
            // thread, or a context change (disconnect, new turn, cancel) while the
            // sound was built, means it never plays. True when the start was refused.
            const auto refusedBeforePlay = [&]() {
                if (!argTicket->cancelReason().empty() || argTicket->ended()) {
                    stopAndFail("cancelled");
                    return true;
                }
                if (const char* fence = fenceFailure(argTicket->job(), nullptr)) {
                    stopAndFail(fence);
                    return true;
                }
                return false;
            };
            if (refusedBeforePlay()) {
                return;
            }
            // BFA copies eligible dialogue bytes; our original stays with the source voice.
            if (argTicket->job().spokenAllDialogue) {
                facialTried = true;
                facialResult = FacialAnimation::prepare(facial, actor->GetFormID(), handle->bytes);
            }
            // Prepare may take time, so the same checks run again immediately before Play;
            // a refusal stops the sound and ends the prepared BFA line.
            if (facialTried && refusedBeforePlay()) {
                return;
            }
            argTicket->markPlayAttempted();
            result = handle->source->Start();
            if (FAILED(result)) {
                logVoice("voice_backend_error", *argTicket, " stage=start hresult=" + std::to_string(result));
                stopAndFail("playback_failed");
                return;
            }
            memberActiveVoice = ActiveVoice{ argTicket, std::move(handle), std::chrono::steady_clock::now() };
            handleOpen = false;
            memberActiveVoice->facial = facial;
            facial = {};
        } catch (...) {
            // Stop the unowned sound and end its BFA line before the start task's guard settles the ticket.
            if (handleOpen) {
                stopHandle(*handle, argTicket);
            }
            FacialAnimation::end(facial, false);
            throw;
        }
        logVoice("voice_started", *argTicket, " backend=xaudio2");
        if (facialTried) {
            try {
                logVoice("voice_face_prepare", *argTicket, " result=" + std::to_string(facialResult));
            } catch (...) {
                // A lost log line never changes the playing voice.
            }
        }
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
    // A sequence ending first cancels its retained line and stops that exact line if it is still
    // active, so the line's stop result is final before the ending is classified.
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
        const auto& line = argTicket->sequenceLine();
        if (line) {
            // A queued start of this line can no longer claim playback. Only the exact line
            // ticket is matched, never the turn ID, so a newer or unrelated voice is kept.
            // Running again after a failed ending is safe: cancel and the stop happen once.
            line->cancel(argTicket->reason());
            if (memberActiveVoice && memberActiveVoice->ticket == line) {
                const auto reason = line->cancelReason();
                endActive(reason.empty() ? "cancelled" : reason.c_str());
            }
        }
        if (!memberActiveVoice || memberActiveVoice->ticket != argTicket) {
            memberContext.endVoice(fences.turnRevision);
        }
        if (memberTurnOwner) {
            // Every stop of this ticket's handle ran before this point (endActive and startTicket
            // stop before settling; step() above stops a forced settle), so the flag is final here.
            // The same holds for the retained line: game-thread tasks run one at a time, and the
            // line was either stopped by an earlier task, stopped just above, or never started.
            // Earlier lines need no check: the request worker replaces its line only after that
            // line settled spoken with a spoken receipt, and a spoken line was never stopped by us.
            const bool spoken = argTicket->sequenceResult().value_or(argTicket->spoken());
            if (argTicket->stopUncertain() || (line && line->stopUncertain())) {
                memberTurnOwner->voiceEnded(fences.turnId, VoiceEnding::STOP_UNCERTAIN, argTicket->reason());
            } else if (spoken) {
                memberTurnOwner->voiceEnded(fences.turnId, VoiceEnding::SPOKEN, std::string());
            } else {
                memberTurnOwner->voiceEnded(fences.turnId, VoiceEnding::NOT_SPOKEN, argTicket->reason());
            }
        }
    }

    // Any thread (voice worker or request dispatch): keeps an ended ticket for
    // applyDeferredEnds() after its task could not be queued, and logs the
    // enqueue failure, naming a dropped oldest ending.
    void GameVoice::deferEnd(const std::shared_ptr<VoiceTicket>& argTicket) {
        const bool dropped = keepEnd(argTicket, false);
        SkseTasks::reportEnqueueFailure(dropped ? "voice_ended_oldest_dropped" : "voice_ended");
    }

    // Any thread: when the array is full the oldest is dropped; the newest endings are
    // the ones a live chat panel or voice turn can still be waiting for.
    bool GameVoice::keepEnd(const std::shared_ptr<VoiceTicket>& argTicket, bool argRetried) {
        std::lock_guard lock(memberDeferredMutex);
        bool            dropped = false;
        if (memberDeferredCount == MAX_DEFERRED_VOICE_ENDS) {
            // Losing a cleanup acknowledgement cannot make automatic capture look safe.
            // It is never reported to the chat panel, so only the hold is marked.
            memberDeferredEnds[0]->observeOutputStop(false, false, false, false);
            std::move(memberDeferredEnds.begin() + 1, memberDeferredEnds.end(), memberDeferredEnds.begin());
            std::move(memberDeferredRetried.begin() + 1, memberDeferredRetried.end(), memberDeferredRetried.begin());
            --memberDeferredCount;
            dropped = true;
        }
        memberDeferredRetried[memberDeferredCount] = argRetried;
        memberDeferredEnds[memberDeferredCount++] = argTicket;
        memberEndsDeferred = true;
        return dropped;
    }

    // Game thread, inside the catch of a start or state-check task. Each cleanup step has
    // its own guard, so one failure never skips the stop or the release of the active
    // slot, and a newer active voice is never touched. A voice already stopped (or ended
    // on its own) before the throw is not stopped again. The log line comes last and the
    // cleanup never depends on it.
    void GameVoice::failVoiceTask(const char* argEvent, const std::shared_ptr<VoiceTicket>& argTicket) noexcept {
        const auto error = std::current_exception();
        if (argTicket && memberActiveVoice && memberActiveVoice->ticket == argTicket) {
            if (!memberActiveVoice->stopped) {
                // An unconfirmed stop keeps the capture hold and is reported as uncertain.
                stopHandle(*memberActiveVoice->handle, argTicket);
                memberActiveVoice->stopped = true;
            }
            FacialAnimation::end(memberActiveVoice->facial, false);
            try {
                argTicket->finish(false, "playback_failed");
            } catch (...) {
                // Left unsettled, the voice worker settles it itself after the job's deadline.
            }
            try {
                memberContext.endVoice(argTicket->job().fences.turnRevision);
            } catch (...) {
                // The voice turn stays held until the ticket's ending or the sequence's final ending releases it.
            }
            memberActiveVoice.reset();
        } else if (argTicket) {
            try {
                argTicket->finish(false, "playback_failed");
            } catch (...) {
                // Left unsettled, the voice worker settles it itself after the job's deadline.
            }
        }
        const std::string_view speechId = argTicket ? std::string_view(argTicket->job().speech.speechId) : std::string_view();
        memberLog.writeFailure(argEvent, argTicket ? "speech_id=" : "", speechId, error);
    }

    // Game thread, inside the catch after settling an ending threw. settleEnded() can run
    // again safely: the chat panel ignores an ending for a turn it no longer holds, and
    // endVoice() releases only this exact turn revision. One retry bounds the log lines
    // and the time a failing ending holds its output reservation and a list slot.
    void GameVoice::retryEnd(const std::shared_ptr<VoiceTicket>& argTicket, bool argRetried) noexcept {
        const auto error = std::current_exception();
        if (argRetried) {
            // As for a dropped ending, losing its cleanup acknowledgement keeps automatic capture unavailable.
            argTicket->observeOutputStop(false, false, false, false);
            memberLog.writeFailure("voice_end_error_abandoned", "speech_id=", argTicket->job().speech.speechId, error);
            return;
        }
        const char* event = "voice_end_error";
        try {
            if (keepEnd(argTicket, true)) {
                event = "voice_end_error_oldest_dropped";
            }
        } catch (...) {
            // Not even kept: as for a dropped ending, only the capture hold is marked.
            argTicket->observeOutputStop(false, false, false, false);
            event = "voice_end_error_lost";
        }
        memberLog.writeFailure(event, "speech_id=", argTicket->job().speech.speechId, error);
    }

    // Game thread: the tickets are moved out under the lock and settled after it is
    // released, in the order their ending tasks would have run. Each one settles under
    // its own guard, so a failed ending is retried once on a later run and never drops
    // the later ones. The recovery log line is written after settling and is best effort.
    void GameVoice::applyDeferredEnds() {
        if (memberEndsDeferred.exchange(false)) {
            std::array<std::shared_ptr<VoiceTicket>, MAX_DEFERRED_VOICE_ENDS> ended;
            std::array<bool, MAX_DEFERRED_VOICE_ENDS>                      retried{};
            std::size_t                                                    count = 0;
            {
                std::lock_guard lock(memberDeferredMutex);
                count = memberDeferredCount;
                for (std::size_t i = 0; i < count; ++i) {
                    ended[i] = std::move(memberDeferredEnds[i]);
                    retried[i] = memberDeferredRetried[i];
                }
                memberDeferredCount = 0;
            }
            for (std::size_t i = 0; i < count; ++i) {
                try {
                    settleEnded(ended[i]);
                } catch (...) {
                    retryEnd(ended[i], retried[i]);
                    continue;
                }
                try {
                    logVoice("voice_end_recovered", *ended[i]);
                } catch (...) {
                    // The ending is already settled; a failed log line is reported and never re-keeps it.
                    memberLog.writeFailure("voice_end_recovered_log_error", "speech_id=", ended[i]->job().speech.speechId, std::current_exception());
                }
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
            tasks->AddTask([this, argTicket]() {
                // A throw inside the task fails the ticket closed instead of leaving the game thread.
                try {
                    memberOwner.startTicket(argTicket);
                } catch (...) {
                    memberOwner.failVoiceTask("voice_start_error", argTicket);
                }
            });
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
                // A check never starts a voice, so a failure may stop only the one active as it began.
                std::shared_ptr<VoiceTicket> checked;
                if (memberOwner.memberActiveVoice) {
                    checked = memberOwner.memberActiveVoice->ticket;
                }
                try {
                    memberOwner.step();
                } catch (...) {
                    memberOwner.failVoiceTask("voice_poll_error", checked);
                }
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
                // Earlier endings that could not be queued settle first, in order. A failure
                // there is logged and never skips this ending.
                try {
                    memberOwner.memberRunDeferred();
                } catch (...) {
                    memberOwner.memberLog.writeFailure("voice_deferred_work_error", "speech_id=", argTicket->job().speech.speechId, std::current_exception());
                }
                // A failed ending is kept for the next deferred run instead of being lost.
                try {
                    memberOwner.settleEnded(argTicket);
                } catch (...) {
                    memberOwner.retryEnd(argTicket, false);
                }
            });
        } catch (...) {
            memberOwner.deferEnd(argTicket);
        }
    }
}
