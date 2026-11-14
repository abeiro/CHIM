// SpeakerManager implementation. The flow of one line (speak) replaces the old plugin's
// DownloadAndPlay: download, begin on the game thread, play, then tick until the line ends.

#include "features/speech/SpeakerManager.h"

#include "features/speech/FacialAnimation.h"
#include "features/speech/VanillaVoiceMute.h"

#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "net/ApiClient.h"
#include "skyrim/Papyrus.h"
#include "skyrim/Subtitles.h"
#include "ui/ChatView.h"
#include "skyrim/ActorCondition.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <future>
#include <unordered_map>

namespace chim {
    namespace {
        // Expression names the server may send, mapped to the game's expression override index.
        const std::unordered_map<std::string, int> EXPRESSIONS = {
            {"DialogueAnger", 0}, {"DialogueFear", 1}, {"DialogueHappy", 2}, {"DialogueSad", 3}, {"DialogueSurprise", 4}, {"DialoguePuzzled", 5},
            {"DialogueDisgusted", 6}, {"MoodNeutral", 7}, {"MoodAnger", 8}, {"MoodFear", 9}, {"MoodHappy", 10}, {"MoodSad", 11},
            {"MoodSurprise", 12}, {"MoodPuzzled", 13}, {"MoodDisgusted", 14}, {"CombatAnger", 15}, {"CombatShout", 16}};
        constexpr float EXPRESSION_STRENGTH = 0.9f;
        // While this is above 0 the engine treats the actor as talking, so it does not reset the mouth.
        constexpr float SPEAKING_VOICE_TIMER = 10.0f;
        constexpr float PI = 3.14159265358979323846f;

        // The actor that speaks argSpeakerId: the player stands in for the narrator.
        RE::Actor* speakerActor(RE::FormID argSpeakerId) {
            if (argSpeakerId == SpeechLine::NARRATOR_ID || argSpeakerId == SpeechLine::PLAYER_ID) {
                return RE::PlayerCharacter::GetSingleton();
            }
            return RE::TESForm::LookupByID<RE::Actor>(argSpeakerId);
        }

        // Game thread. Speaker and listener keep their vanilla voice silent for [Audio]
        // VanillaVoiceRestoreSeconds after a line, so they do not bark between Rechat turns; a new
        // line for either in that time keeps it silent. Unmuted ids (player, narrator, 0) are ignored.
        void releaseVanillaVoices(RE::FormID argSpeakerId, RE::FormID argListenerId) {
            const float seconds = Config::get().audio.vanillaVoiceRestoreSeconds;
            VanillaVoiceMute::releaseLater(argSpeakerId, seconds);
            if (argListenerId != argSpeakerId) {
                VanillaVoiceMute::releaseLater(argListenerId, seconds);
            }
        }

        // Head node position, or the reference position when the head is not loaded.
        RE::NiPoint3 headPosition(RE::Actor* argActor) {
            if (auto* root = argActor->Get3D()) {
                if (auto* head = root->GetObjectByName("NPC Head [Head]")) {
                    const auto& position = head->world.translate;
                    if (std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z)) {
                        return position;
                    }
                }
            }
            return argActor->GetPosition();
        }

        // Marks the speaker quiet again when speak() leaves, on every path, and wakes a waiting hold.
        class SpeakingScope {
        public:
            // speaking was set to true under argMutex by the caller.
            SpeakingScope(std::mutex& argMutex, bool& argSpeaking, std::condition_variable& argQuiet) : mutex(argMutex), speaking(argSpeaking), quiet(argQuiet) {}

            // Runs after the line's audio was stopped and its face handed back.
            ~SpeakingScope() {
                {
                    std::lock_guard lock(mutex);
                    speaking = false;
                }
                quiet.notify_all();
            }

            SpeakingScope(const SpeakingScope&) = delete;
            SpeakingScope& operator=(const SpeakingScope&) = delete;

        private:
            std::mutex&              mutex;
            bool&                    speaking;
            std::condition_variable& quiet;
        };
    }

    SpeakerManager& SpeakerManager::get() {
        // Heap allocated and never deleted, so no destructor joins the worker at process exit.
        static auto* instance = new SpeakerManager();
        return *instance;
    }

    bool SpeakerManager::start() {
        // AudioManager is started here, with the distance setting, so speech owns its audio setup.
        std::lock_guard lock(mutex);
        if (running) {
            return true;
        }
        if (!AudioManager::get().start(Config::get().audio.distanceScaler)) {
            return false;
        }
        try {
            worker = std::thread(&SpeakerManager::run, this);
        } catch (const std::system_error& argError) {
            spdlog::error("speech_disabled reason=thread_start_failed code={}", argError.code().value());
            return false;
        }
        running = true;
        return true;
    }

    bool SpeakerManager::say(SpeechLine argLine) {
        // Bounded: a flood of lines is refused and logged, never buffered without limit. While the
        // microphone is held, and for lines announced before the last hold ended, the line is
        // reported skipped so the server does not wait for it.
        if (!isCurrent(argLine.originEpoch)) {
            spdlog::info("speech_line_skipped reason=game_replaced utterance_id={}", argLine.utteranceId);
            report(argLine, SpeechOutcome::SKIPPED);
            return false;
        }
        bool heldBack = false;
        {
            std::lock_guard lock(mutex);
            heldBack = microphoneHolder != 0 || (argLine.microphoneEpoch && *argLine.microphoneEpoch != currentMicrophoneEpoch.load());
            if (!heldBack) {
                if (!running || queue.size() >= MAX_QUEUED_LINES || (argLine.commentCurrent && (processingOrdinaryLine || !queue.empty()))) {
                    spdlog::warn("speech_line_refused reason={} utterance_id={}", running ? "queue_full" : "not_running", argLine.utteranceId);
                    return false;
                }
                queue.push_back(std::move(argLine));
            }
        }
        if (heldBack) {
            spdlog::info("speech_line_skipped reason=microphone_hold utterance_id={}", argLine.utteranceId);
            report(argLine, SpeechOutcome::SKIPPED);
            return false;
        }
        wakeUp.notify_one();
        return true;
    }

    void SpeakerManager::stopAll() {
        // Invalidate fetched lines and serialize the stop with the final playback check.
        std::lock_guard lock(mutex);
        queue.clear();
        ++currentMicrophoneEpoch;
        ++stopGeneration;
        AudioManager::get().stop();
    }

    void SpeakerManager::stopObsoleteNarrator() {
        std::lock_guard lock(mutex);
        if (activeNarrator && !activeNarrator()) {
            AudioManager::get().stop();
        }
    }

    // The worker publishes this witness under the same lock as its audio start.
    void SpeakerManager::stopObsoleteCompanionComment() {
        std::lock_guard lock(mutex);
        if (activeComment && !activeComment()) {
            AudioManager::get().stop();
            activeComment = nullptr;
        }
    }

    // Generation is checked by its owner; this covers everything already in speech.
    bool SpeakerManager::busyForCompanionComment() {
        std::lock_guard lock(mutex);
        return microphoneHolder || processingOrdinaryLine ||
            std::any_of(queue.begin(), queue.end(), [](const SpeechLine& line) { return !line.commentCurrent; });
    }

    // Withdraws queued or active book speech without stopping unrelated dialogue.
    void SpeakerManager::setReadingChain(const std::string& argChain) {
        std::lock_guard lock(mutex);
        readingChain = argChain;
        ++readingEpoch;
    }

    bool SpeakerManager::holdForMicrophone(std::uint64_t argTakeId, std::chrono::milliseconds argTimeout, const std::function<bool()>& argCurrent) {
        // 1. Take the hold: later lines are refused, queued ones skipped, the line being spoken stopped.
        // 2. Wait, on the calling worker only, for that line to end; the speaker's worker may be in a
        //    game-thread task, which keeps running because the game thread never waits here.
        // 3. Stop the audio thread's voice and wait until it reports this stop carried out, because
        //    playingId() alone can read 0 before an earlier play() was applied.
        const auto             deadline = std::chrono::steady_clock::now() + argTimeout;
        std::deque<SpeechLine> skipped;
        bool                   workerRunning = false;
        {
            std::lock_guard lock(mutex);
            // A retired narrator take cannot clear speech that entered before this lock.
            if (argCurrent && !argCurrent()) {
                return false;
            }
            microphoneHolder = argTakeId;
            ++currentMicrophoneEpoch;
            ++stopGeneration;
            skipped.swap(queue);
            workerRunning = running;
        }
        for (const auto& line : skipped) {
            report(line, SpeechOutcome::SKIPPED);
        }
        // Without the worker and its audio thread nothing can be playing.
        if (!workerRunning) {
            return true;
        }

        bool quietInTime = false;
        {
            std::unique_lock lock(mutex);
            quietInTime = quiet.wait_until(lock, deadline, [this]() { return !speaking; });
        }
        auto&      player = AudioManager::get();
        const auto stopId = player.stop();
        while (quietInTime && (player.appliedId() < stopId || player.playingId() != 0)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                quietInTime = false;
                break;
            }
            std::this_thread::sleep_for(AudioManager::AUDIO_TICK);
        }
        if (!quietInTime) {
            spdlog::warn("speech_hold_failed take={} reason=voice_did_not_stop", argTakeId);
            releaseMicrophone(argTakeId);
            return false;
        }
        spdlog::info("speech_hold_started take={} skipped_lines={}", argTakeId, skipped.size());
        return true;
    }

    void SpeakerManager::releaseMicrophone(std::uint64_t argTakeId) {
        // A new epoch here as well, so a line announced during the hold but fetched after it stays silent.
        std::lock_guard lock(mutex);
        if (argTakeId == 0 || microphoneHolder != argTakeId) {
            return;
        }
        microphoneHolder = 0;
        ++currentMicrophoneEpoch;
        spdlog::info("speech_hold_ended take={}", argTakeId);
    }

    void SpeakerManager::run() {
        // A line that throws is logged and skipped; the worker keeps serving the queue.
        while (true) {
            SpeechLine line;
            std::uint64_t generation;
            {
                std::unique_lock lock(mutex);
                wakeUp.wait(lock, [this]() { return !queue.empty(); });
                line = std::move(queue.front());
                queue.pop_front();
                processingOrdinaryLine = !line.commentCurrent;
                generation = stopGeneration.load();
            }
            try {
                if (line.narrator) {
                    speakNarrator(line, generation);
                } else {
                    speak(line, generation);
                }
            } catch (const std::exception& argError) {
                spdlog::error("speech_line_failed utterance_id={} error={}", line.utteranceId, argError.what());
                std::lock_guard lock(mutex);
                activeNarrator = nullptr;
                AudioManager::get().stop();
            }
            {
                std::lock_guard lock(mutex);
                activeComment = nullptr;
                processingOrdinaryLine = false;
            }
        }
    }

    // An actorless reply can play only after its guarded HUD cue is admitted.
    void SpeakerManager::speakNarrator(const SpeechLine& argLine, std::uint64_t argGeneration) {
        const auto& narrator = *argLine.narrator;
        if (!narrator.audio || !narrator.current || narrator.name.empty() || argLine.text.empty()) {
            spdlog::info("narrator_playback_skipped reason=incomplete_line");
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }
        const auto current = [&]() {
            return stopGeneration.load() == argGeneration && isCurrent(argLine.originEpoch) && narrator.current();
        };
        bool admitted = false;
        {
            std::lock_guard lock(mutex);
            admitted = microphoneHolder == 0 && current() &&
                (!argLine.microphoneEpoch || *argLine.microphoneEpoch == currentMicrophoneEpoch.load());
            speaking = admitted;
        }
        if (!admitted) {
            spdlog::info("narrator_playback_skipped reason=initial_admission");
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }
        SpeakingScope speakingScope(mutex, speaking, quiet);

        // A quick server reply can arrive before the accepted chat submission releases focus.
        const auto cueDeadline = std::chrono::steady_clock::now() + GAME_THREAD_TIMEOUT;
        std::uint64_t cue = 0;
        while (cue == 0 && current() && std::chrono::steady_clock::now() < cueDeadline) {
            cue = ChatView::offerNarratorCue(argLine.originEpoch, narrator.admission, cueDeadline);
            if (cue == 0) {
                std::this_thread::sleep_for(AudioManager::AUDIO_TICK);
            }
        }
        const auto waitForCue = [&](ChatView::CueState argWaiting) {
            auto state = ChatView::narratorCueState(cue);
            while (state == argWaiting && current()) {
                std::this_thread::sleep_for(AudioManager::AUDIO_TICK);
                state = ChatView::narratorCueState(cue);
            }
            return state;
        };
        if (waitForCue(ChatView::CueState::Offered) != ChatView::CueState::Ready || !current() ||
            !ChatView::showNarratorCue(cue, Text::limit(narrator.name, 60) + ": " + Text::limit(argLine.text, 160)) ||
            waitForCue(ChatView::CueState::Pending) != ChatView::CueState::Rendered || !current()) {
            ChatView::clearNarratorCue(cue);
            spdlog::info("narrator_playback_skipped reason=cue_unavailable_or_stale");
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }
        spdlog::info("narrator_cue_rendered cue={}", cue);

        const auto& audio = Config::get().audio;
        const auto volume = audio.volume / 100.0f * (audio.headVoiceVolume / 100.0f);
        auto& player = AudioManager::get();
        auto witness = narrator.current;
        std::uint64_t line = 0;
        {
            // Feature cancellation clears the witness first, then takes this same speaker lock
            // before stopping an obsolete line. A stopped line cannot be admitted afterward.
            std::lock_guard lock(mutex);
            if (microphoneHolder == 0 && current() && (!argLine.microphoneEpoch || *argLine.microphoneEpoch == currentMicrophoneEpoch.load())) {
                ChatView::admitNarratorOutput(cue, [&]() {
                    player.setPlacement(AudioPlacement{});
                    player.setPaused(false);
                    line = player.play(narrator.audio, volume, true);
                    activeNarrator = std::move(witness);
                });
            }
        }
        if (line == 0) {
            ChatView::clearNarratorCue(cue);
            spdlog::info("narrator_playback_skipped reason=output_admission");
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }

        const auto timeout = std::chrono::steady_clock::now() +
            std::chrono::duration<double>(narrator.audio->durationSeconds() + 2.0);
        bool delivered = false;
        bool outputStopped = false;
        while (current() && std::chrono::steady_clock::now() < timeout) {
            if (player.outputCompletedId() == line) {
                delivered = true;
                break;
            }
            // The backend clears playing before publishing qualified output for a drained buffer.
            if (player.appliedId() >= line && player.playingId() != line && player.completedId() != line) {
                outputStopped = true;
                break;
            }
            std::this_thread::sleep_for(AudioManager::AUDIO_TICK);
        }
        bool stillCurrent;
        {
            std::lock_guard lock(mutex);
            stillCurrent = current();
            delivered = delivered && stillCurrent;
            if (!delivered) {
                player.stop();
            }
            activeNarrator = nullptr;
        }
        ChatView::clearNarratorCue(cue);
        if (delivered) {
            spdlog::info("narrator_output_completed cue={} line={}", cue, line);
        } else if (stillCurrent) {
            const char* reason = outputStopped ? "output_stopped" : "output_timeout";
            spdlog::warn("narrator_playback_incomplete reason={} line={}", reason, line);
        } else {
            spdlog::info("narrator_playback_incomplete reason=stale line={}", line);
        }
        report(argLine, delivered ? SpeechOutcome::OUTPUT_COMPLETED : SpeechOutcome::INTERRUPTED);
    }

    void SpeakerManager::speak(const SpeechLine& argLine, std::uint64_t argGeneration) {
        // 1. Download the audio (a failed download falls back to timed subtitles, as before).
        // 2. Begin on the game thread: subtitle and expression; skip the line if the speaker is gone.
        // 3. Play and tick: each tick moves the mouth and reads positions, pause and speaker state.
        // 4. End: close the mouth and stop the audio.
        // A stop or microphone hold is checked before the begin task, before BFA and play, and on every
        // tick, so a line downloaded across a stop never makes a sound.
        std::uint64_t readingOrigin = 0;
        if (argLine.requireAudio) {
            bool current = false;
            {
                std::lock_guard lock(mutex);
                current = !readingChain.empty() && argLine.chainId == readingChain;
                readingOrigin = readingEpoch.load();
            }
            if (!current) {
                report(argLine, SpeechOutcome::SKIPPED);
                return;
            }
        }
        const auto stoppedByInput = [&]() {
            return stopGeneration.load() != argGeneration || (argLine.requireAudio && readingEpoch.load() != readingOrigin) ||
                (argLine.commentCurrent && !argLine.commentCurrent()) || (argLine.journalCurrent && !argLine.journalCurrent());
        };
        const auto& audio = Config::get().audio;
        const auto  wav = download(argLine);
        if ((argLine.requireAudio || argLine.commentCurrent) && !wav) {
            spdlog::info("speech_line_skipped reason=audio_required utterance_id={}", argLine.utteranceId);
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }
        if (argLine.journalActorsCurrent && !argLine.journalActorsCurrent()) {
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }
        if (argLine.commentActorsCurrent && !argLine.commentActorsCurrent()) {
            spdlog::info("companion_comment_playback_refused reason=actor_recheck chain_id={}", argLine.chainId);
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }
        // Rechat follows the line whether it plays audio or timed subtitles.
        const bool trackRechat = argLine.checkRechatOutput && argLine.checkRechatOutput();
        const bool trackPresentation = static_cast<bool>(argLine.onPresentation);
        if (argLine.rechatChild && !trackRechat) {
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }
        bool        stopped = false;
        {
            std::lock_guard lock(mutex);
            stopped = stoppedByInput() || microphoneHolder != 0 || !isCurrent(argLine.originEpoch);
            speaking = !stopped;
        }
        if (stopped) {
            spdlog::info("speech_line_skipped reason=stopped_before_start utterance_id={}", argLine.utteranceId);
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }
        SpeakingScope speakingScope(mutex, speaking, quiet);
        // The task gets its own copy of the line and result, because it may run after a timeout.
        auto began = std::make_shared<std::atomic<bool>>(false);
        auto subtitleDispatched = trackPresentation ? std::make_shared<std::atomic<bool>>(false) : nullptr;
        if (!runOnGameThread([began, subtitleDispatched, line = argLine, readingOrigin]() {
                if (!line.requireAudio || get().readingEpoch.load() == readingOrigin) {
                    *began = beginOnGameThread(line, subtitleDispatched.get());
                }
            })) {
            // The begin task may still run late. Game-thread tasks run in the order they were queued,
            // so this cleanup runs right after it and before any later line's begin: a subtitle it
            // showed for this abandoned line is taken off again, and nothing of a newer line is touched.
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                const auto speakerId = argLine.speakerId;
                const auto listenerId = argLine.listenerId;
                const auto originEpoch = argLine.originEpoch;
                tasks->AddTask([began, speakerId, listenerId, originEpoch, isComment = static_cast<bool>(argLine.commentCurrent)]() {
                    releaseVanillaVoices(speakerId, listenerId);
                    if (!isComment && *began && ownsActor(originEpoch)) {
                        clearSpeaker(speakerId, speakerId != SpeechLine::NARRATOR_ID);
                    }
                });
            }
            spdlog::warn("speech_line_skipped reason=game_thread_timeout utterance_id={}", argLine.utteranceId);
            if (trackPresentation) {
                report(argLine, SpeechOutcome::SKIPPED, "unknown");
            } else {
                report(argLine, SpeechOutcome::SKIPPED);
            }
            return;
        }
        if (!*began) {
            spdlog::info("speech_line_skipped reason=speaker_unavailable utterance_id={} speaker={:08X}", argLine.utteranceId, argLine.speakerId);
            report(argLine, SpeechOutcome::SKIPPED);
            return;
        }

        const bool isHeadVoice = argLine.speakerId == SpeechLine::NARRATOR_ID || argLine.speakerId == SpeechLine::PLAYER_ID;
        const bool moveMouth = argLine.speakerId != SpeechLine::NARRATOR_ID;
        float      volume = audio.volume / 100.0f * argLine.volumeBoost;
        if (isHeadVoice) {
            volume *= audio.headVoiceVolume / 100.0f;
        }

        double duration = wav ? wav->durationSeconds() : estimateSeconds(argLine.text);
        if (!wav && argLine.speakerId == SpeechLine::PLAYER_ID) {
            duration = 2.0;
        }
        const double speakingSeconds = std::max(0.0, duration - audio.postClip);
        const auto   profile = REL::Module::IsVR() ? LipSync::Profile::VR : LipSync::Profile::FLAT;
        LipSync      lipSync(argLine.phonetic.empty() ? argLine.text : argLine.phonetic, speakingSeconds, wav ? wav->findSilences(audio.preClip) : std::vector<SilenceSpan>{},
                 profile, Config::get().lipSync.intensity);

        auto&      player = AudioManager::get();
        bool       aborted = stoppedByInput();
        // Better Facial Animations, when enabled and installed (flat Skyrim only), gets a copy of the WAV
        // before playback. Our own lip sync keeps writing until BFA reports it is animating, and takes
        // over again if BFA stops early. The FacialLine is only touched in game-thread tasks.
        auto facial = std::make_shared<FacialLine>();
        const auto originEpoch = argLine.originEpoch;
        if (!aborted && wav && moveMouth && profile == LipSync::Profile::FLAT && Config::get().lipSync.betterFacialAnimations) {
            const auto prepareSpeaker = argLine.speakerId;
            runOnGameThread([facial, prepareSpeaker, wav, originEpoch, handle = argLine.commentSpeaker, current = argLine.commentCurrent]() {
                if (!isCurrent(originEpoch) || (current && (!current() || handle.get().get() != speakerActor(prepareSpeaker)))) {
                    return;
                }
                if (auto* actor = speakerActor(prepareSpeaker)) {
                    FacialAnimation::prepare(*facial, actor->GetFormID(), wav->fileBytes());
                }
            });
        }

        aborted = aborted || stoppedByInput() || (argLine.rechatChild && !argLine.rechatActorsCurrent());
        if (!aborted && argLine.commentActorsCurrent) {
            aborted = !argLine.commentActorsCurrent();
        }
        if (!aborted && argLine.journalActorsCurrent) {
            aborted = !argLine.journalActorsCurrent();
        }
        const bool trackRelationship = argLine.relationshipOutputCompleted && !argLine.requireAudio && !trackPresentation &&
            argLine.speakerId != SpeechLine::PLAYER_ID && argLine.speakerId != SpeechLine::NARRATOR_ID;
        std::uint64_t lineId = 0;
        {
            std::lock_guard lock(mutex);
            aborted = aborted || stoppedByInput() || (argLine.commentCurrent &&
                std::any_of(queue.begin(), queue.end(), [](const SpeechLine& line) { return !line.commentCurrent; }));
            if (wav && !aborted) {
                lineId = player.play(wav, volume, trackRechat || trackPresentation || trackRelationship || argLine.commentCurrent);
                if (lineId && argLine.commentCurrent) {
                    activeComment = argLine.commentCurrent;
                    argLine.commentStarted();
                }
            }
        }
        spdlog::info("speech_line_started utterance_id={} speaker={:08X} audio={} duration={:.2f}", argLine.utteranceId, argLine.speakerId, wav != nullptr,
            duration);
        // The Rechat receipt goes out as the line starts, so the next turn is prepared while it plays.
        if (trackRechat && !aborted && argLine.onRechatStarted) {
            argLine.onRechatStarted();
        }

        // Line time excludes paused stretches; it drives the mouth and the end of the line.
        const auto tick = std::chrono::microseconds(static_cast<long long>(Config::get().lipSync.resolutionMicroseconds));
        auto       state = std::make_shared<TickState>();
        auto       lastTick = std::chrono::steady_clock::now();
        double     lineSeconds = 0;
        bool       paused = false;
        // Preserve an intentional audio tail cut. At default timing the observed line gets a completion grace interval.
        const bool fullPlayback = argLine.requireAudio || argLine.commentCurrent || trackRechat || trackPresentation ||
            (trackRelationship && audio.postClip <= static_cast<float>(TRAILING_SECONDS));
        const double playbackSeconds = fullPlayback ? duration : speakingSeconds;
        bool commentAudible = false;
        while (!aborted && lineSeconds < playbackSeconds + TRAILING_SECONDS) {
            std::this_thread::sleep_for(tick);
            const auto now = std::chrono::steady_clock::now();
            const double step = std::chrono::duration<double>(now - lastTick).count();
            lastTick = now;

            Snapshot snapshot;
            bool     hasSnapshot = false;
            {
                std::lock_guard lock(state->mutex);
                snapshot = state->snapshot;
                hasSnapshot = state->hasSnapshot;
            }
            if (stoppedByInput() || (hasSnapshot && snapshot.speakerGone) ||
                (argLine.rechatChild && !argLine.rechatActorsCurrent())) {
                aborted = true;
                break;
            }
            if (argLine.commentCurrent && !commentAudible && lineId && player.outputStartedId() == lineId) {
                commentAudible = true;
                if (const auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([line = argLine]() { beginOnGameThread(line, nullptr, true); });
                }
            }
            const bool shouldPause = audio.pauseWithMenus && hasSnapshot && snapshot.gamePaused;
            if (shouldPause != paused) {
                paused = shouldPause;
                player.setPaused(paused);
            }
            // While paused the line's time stands still and the mouth is left as it is, but the game
            // is still read, so the line resumes when the menu closes.
            VisemeFrame frame;
            if (!paused) {
                lineSeconds += step;
                const bool applied = !fullPlayback || player.appliedId() >= lineId;
                if (lineId && applied && player.playingId() != lineId && lineSeconds > TRAILING_SECONDS) {
                    break;
                }
                // After the lead-in the voice follows the speaker; until then it stays where it started.
                if (lineId && hasSnapshot && lineSeconds > audio.preClip) {
                    player.setPlacement(audio.spatial && !isHeadVoice ? placementFor(snapshot) : AudioPlacement{});
                }
                frame = lipSync.advance(lineSeconds, step);
            }

            // At most one task in flight: a slow frame skips mouth updates instead of queuing them up.
            if (!state->taskPending.exchange(true)) {
                const auto* tasks = SKSE::GetTaskInterface();
                if (!tasks) {
                    state->taskPending = false;
                    continue;
                }
                const auto speakerId = argLine.speakerId;
                const bool writeMouth = moveMouth && !paused && (!argLine.commentCurrent || commentAudible);
                const auto audioSeconds = lineId ? player.elapsedSeconds() : lineSeconds;
                tasks->AddTask([state, speakerId, writeMouth, frame, facial, audioSeconds, originEpoch,
                                   handle = argLine.commentSpeaker, current = argLine.commentCurrent]() {
                    // A line of a replaced game reads as a gone speaker, so the same FormID in the new
                    // game is never touched. BFA follows the audio clock; while it animates, our own
                    // mouth frames are not written.
                    if (!isCurrent(originEpoch) || (current && (!current() || handle.get().get() != speakerActor(speakerId)))) {
                        std::lock_guard lock(state->mutex);
                        state->snapshot = Snapshot{};
                        state->snapshot.speakerGone = true;
                        state->hasSnapshot = true;
                        state->taskPending = false;
                        return;
                    }
                    if (facial->utterance != 0 && (!current || writeMouth)) {
                        FacialAnimation::observe(*facial);
                        FacialAnimation::sync(*facial, audioSeconds);
                    }
                    const bool bfaAnimating = facial->startedSeen && !facial->terminalSeen;
                    const auto read = tickOnGameThread(speakerId, writeMouth && !bfaAnimating, frame);
                    {
                        std::lock_guard lock(state->mutex);
                        state->snapshot = read;
                        state->hasSnapshot = true;
                    }
                    state->taskPending = false;
                });
            }
        }

        // Withdraw book audio before a game-thread cleanup can wait on a busy frame.
        if (fullPlayback && lineId && (player.appliedId() < lineId || player.playingId() == lineId)) {
            player.stop();
        }
        // Close the mouth, hand the face back to the engine and take the line's subtitle off the screen.
        const auto speakerId = argLine.speakerId;
        const auto listenerId = argLine.listenerId;
        runOnGameThread([speakerId, listenerId, moveMouth, facial, aborted, originEpoch, handle = argLine.commentSpeaker, commentAudible]() {
            // BFA hands the face back to the engine when its utterance ends; that only ends this
            // line's own utterance, so it runs even after a load. The actor is cleaned up in the
            // same game, including while it is not ready, and left alone once another game was loaded,
            // because its FormID may now be a different actor. Tasks run in queue order, so a newer
            // line has not begun yet.
            FacialAnimation::end(*facial, !aborted);
            releaseVanillaVoices(speakerId, listenerId);
            if (ownsActor(originEpoch) && (!handle || (commentAudible && handle.get().get() == speakerActor(speakerId)))) {
                clearSpeaker(speakerId, moveMouth);
            }
        });
        if (!fullPlayback && lineId && player.playingId() == lineId) {
            player.stop();
        }
        spdlog::info("speech_line_ended message_id={} request_id={} chain_id={} aborted={}", argLine.messageId, argLine.requestId, argLine.chainId, aborted);
        const bool outputCompleted = trackRechat && !aborted && !stoppedByInput() && lineId && player.outputCompletedId() == lineId;
        if (trackRelationship && !trackRechat && !argLine.checkRechatOutput && !aborted && !stoppedByInput() &&
            lineId && player.outputCompletedId() == lineId) {
            argLine.relationshipOutputCompleted->store(true);
        }
        const bool audioFailed = ((argLine.requireAudio || argLine.commentCurrent) &&
            (!lineId || (argLine.commentCurrent ? player.outputCompletedId() : player.completedId()) != lineId));
        auto outcome = SpeechOutcome::SPOKEN;
        if (aborted || stoppedByInput()) {
            outcome = argLine.commentCurrent && (!lineId || player.outputStartedId() != lineId) ? SpeechOutcome::SKIPPED : SpeechOutcome::INTERRUPTED;
        } else if (audioFailed) {
            outcome = SpeechOutcome::SKIPPED;
        } else if (outputCompleted) {
            outcome = SpeechOutcome::OUTPUT_COMPLETED;
        }
        if (trackPresentation) {
            const char* presentation = "unknown";
            if (aborted || stoppedByInput()) {
                presentation = "interrupted";
            } else if (lineId && player.outputCompletedId() == lineId) {
                presentation = "audio_completed";
            } else if (!wav && *subtitleDispatched) {
                presentation = "subtitle_only";
            }
            report(argLine, outcome, presentation, *subtitleDispatched);
        } else {
            report(argLine, outcome);
        }
    }

    bool SpeakerManager::isCurrent(std::uint64_t argOriginEpoch) {
        // Lines without a load (0) are not checked.
        return argOriginEpoch == 0 || LoadEpoch::isReady(argOriginEpoch);
    }

    bool SpeakerManager::ownsActor(std::uint64_t argOriginEpoch) {
        // Still the same loaded game, ready or only suspended; lines without a load (0) always are.
        return argOriginEpoch == 0 || LoadEpoch::current() == argOriginEpoch;
    }

    void SpeakerManager::clearSpeaker(RE::FormID argSpeakerId, bool argMoveMouth) {
        // Takes the line's subtitle off the speaker and closes the mouth, if the speaker is still there.
        auto* actor = speakerActor(argSpeakerId);
        if (!actor) {
            return;
        }
        Subtitles::clear(actor);
        // Pairs with Papyrus::fakeDialogueWith in beginOnGameThread, which only NPC lines call.
        if (argSpeakerId != SpeechLine::NARRATOR_ID && argSpeakerId != SpeechLine::PLAYER_ID) {
            Papyrus::endDialogue(actor);
        }
        if (argMoveMouth) {
            actor->GetActorRuntimeData().voiceTimer = 0.0f;
            if (auto* face = actor->GetFaceGenAnimationData()) {
                LipSync::reset(*face);
            }
        }
    }

    void SpeakerManager::report(const SpeechLine& argLine, SpeechOutcome argOutcome, const char* argPresentation, bool argSubtitleDispatched) {
        // A failing callback must not stop the worker from serving the next line.
        try {
            if (argLine.onPresentation) {
                argLine.onPresentation(argPresentation ? argPresentation : "skipped", argSubtitleDispatched);
            } else if (argLine.onEnded) {
                argLine.onEnded(argOutcome);
            }
        } catch (const std::exception& argError) {
            spdlog::error("speech_line_report_failed utterance_id={} error={}", argLine.utteranceId, argError.what());
        }
    }

    std::shared_ptr<const WavData> SpeakerManager::download(const SpeechLine& argLine) const {
        // The path comes from the server; it is used only below /cache/audio/ on the configured API.
        if (argLine.audioPath.empty()) {
            return nullptr;
        }
        auto path = argLine.audioPath;
        path.erase(0, path.find_first_not_of('/'));
        if (path.find("..") != std::string::npos) {
            spdlog::warn("speech_audio_refused reason=path_outside_cache path={}", argLine.audioPath);
            return nullptr;
        }
        auto bytes = ApiClient::get().fetch(AUDIO_PATH_PREFIX + path);
        if (!bytes) {
            return nullptr;
        }
        std::string error;
        auto        wav = WavData::parse(std::move(*bytes), error);
        if (!wav) {
            spdlog::warn("speech_audio_invalid path={} error={}", argLine.audioPath, error);
        }
        return wav;
    }

    bool SpeakerManager::beginOnGameThread(const SpeechLine& argLine, std::atomic<bool>* argSubtitleDispatched, bool argCommentAudible) {
        // Subtitle and expression; the actor must be loaded and alive to speak, and the line must
        // still belong to the game being played when this task runs.
        if (!isCurrent(argLine.originEpoch) || (argLine.journalCurrent && !argLine.journalCurrent())) {
            return false;
        }
        auto* actor = speakerActor(argLine.speakerId);
        if (!actor || !actor->Is3DLoaded() || actor->IsDead()) {
            return false;
        }
        if (argLine.commentCurrent && (!argLine.commentCurrent() || argLine.commentSpeaker.get().get() != actor)) {
            return false;
        }
        if (argLine.commentCurrent && !argCommentAudible) {
            return true;  // Show the comment only after observing its own audio play.
        }
        const bool dispatched = Subtitles::show(actor, argLine.subtitle.empty() ? argLine.text : argLine.subtitle);
        if (argSubtitleDispatched) {
            *argSubtitleDispatched = dispatched;
        }
        if (!argLine.onPresentation) {
            ChatView::addLine(argLine.speakerId == SpeechLine::NARRATOR_ID ? std::string("Narrator") : Text::from(actor->GetDisplayFullName()),
                argLine.subtitle.empty() ? argLine.text : argLine.subtitle, "npc");
        }

        // The vanilla voice stays silent until the line's cleanup task gives it back.
        if (argLine.speakerId != SpeechLine::NARRATOR_ID && argLine.speakerId != SpeechLine::PLAYER_ID) {
            VanillaVoiceMute::mute(actor);
            // The NPC spoken to is silenced too, so it does not bark a vanilla line while it is addressed.
            if (argLine.listenerId != argLine.speakerId && argLine.listenerId != SpeechLine::NARRATOR_ID &&
                argLine.listenerId != SpeechLine::PLAYER_ID) {
                VanillaVoiceMute::mute(RE::TESForm::LookupByID<RE::Actor>(argLine.listenerId));
            }
            // Every NPC line tells other mods it started and turns speaker and listener to each other,
            // as the old version did. Without a listener (0) the NPC faces the player.
            Papyrus::fakeDialogueWith(actor, speakerActor(argLine.listenerId));
        }

        const auto expression = EXPRESSIONS.find(argLine.expression);
        if (argLine.speakerId != SpeechLine::NARRATOR_ID && expression != EXPRESSIONS.end()) {
            if (auto* face = actor->GetFaceGenAnimationData()) {
                RE::BSSpinLockGuard lock(face->lock);
                face->ClearExpressionOverride();
                face->SetExpressionOverride(expression->second, EXPRESSION_STRENGTH);
                face->exprOverride = true;
            }
        }
        return true;
    }

    SpeakerManager::Snapshot SpeakerManager::tickOnGameThread(RE::FormID argSpeakerId, bool argMoveMouth, const VisemeFrame& argFrame) {
        // Mouth frame first, then the positions the worker needs. In VR the listener is the headset
        // (camera root), because the player reference can stay behind the player's real position.
        Snapshot snapshot;
        auto*    actor = speakerActor(argSpeakerId);
        auto*    playerCharacter = RE::PlayerCharacter::GetSingleton();
        if (!actor || !playerCharacter || !actor->Is3DLoaded() || actor->IsDead()) {
            snapshot.speakerGone = true;
            return snapshot;
        }
        if (argMoveMouth) {
            if (auto* face = actor->GetFaceGenAnimationData()) {
                actor->GetActorRuntimeData().voiceTimer = SPEAKING_VOICE_TIMER;
                LipSync::apply(*face, argFrame);
            }
        }

        const auto speaker = headPosition(actor);
        auto       listener = playerCharacter->GetPosition();
        auto*      camera = RE::PlayerCamera::GetSingleton();
        if (REL::Module::IsVR() && camera && camera->cameraRoot) {
            const auto& hmd = camera->cameraRoot->world.translate;
            if (std::isfinite(hmd.x) && std::isfinite(hmd.y) && std::isfinite(hmd.z)) {
                listener = hmd;
            }
        }
        float heading = playerCharacter->GetAngleZ();
        if (Config::get().audio.cameraHeading && camera && camera->currentState) {
            RE::NiQuaternion rotation;
            camera->currentState->GetRotation(rotation);
            const double yaw = -std::atan2(2.0 * (rotation.w * rotation.z + rotation.x * rotation.y), 1.0 - 2.0 * (rotation.y * rotation.y + rotation.z * rotation.z));
            if (std::isfinite(yaw)) {
                heading = static_cast<float>(yaw);
            }
        }
        if (Config::get().audio.invertHeading) {
            heading += PI;
        }

        auto*       ui = RE::UI::GetSingleton();
        snapshot.gamePaused = ui && ui->GameIsPaused() && !ui->IsItemMenuOpen();
        snapshot.speakerX = speaker.x;
        snapshot.speakerY = speaker.y;
        snapshot.speakerZ = speaker.z;
        snapshot.listenerX = listener.x;
        snapshot.listenerY = listener.y;
        snapshot.listenerZ = listener.z;
        snapshot.heading = heading;
        return snapshot;
    }

    AudioPlacement SpeakerManager::placementFor(const Snapshot& argSnapshot) {
        // The old plugin's rotation, kept as is because its InvertHeading option was tuned against it.
        const float x = argSnapshot.speakerX - argSnapshot.listenerX;
        const float y = argSnapshot.speakerY - argSnapshot.listenerY;
        AudioPlacement placement;
        placement.centered = false;
        placement.x = x * std::cos(argSnapshot.heading) - y * std::sin(argSnapshot.heading);
        placement.y = x * std::sin(argSnapshot.heading) + y * std::cos(argSnapshot.heading);
        placement.z = argSnapshot.speakerZ - argSnapshot.listenerZ;
        return placement;
    }

    double SpeakerManager::estimateSeconds(const std::string& argText) {
        // About 360 ms per word plus pauses for punctuation, between 0.9 and 45 seconds.
        int  words = 0;
        int  pauseMs = 0;
        bool inWord = false;
        for (const auto character : argText) {
            const auto letter = static_cast<unsigned char>(character);
            const bool isWordCharacter = std::isalnum(letter) != 0;
            if (isWordCharacter && !inWord) {
                ++words;
            }
            inWord = isWordCharacter;
            if (letter == '.' || letter == '!' || letter == '?') {
                pauseMs += 260;
            } else if (letter == ',' || letter == ';' || letter == ':') {
                pauseMs += 120;
            } else if (letter == '\n' || letter == '\r') {
                pauseMs += 180;
            }
        }
        const int baseMs = words > 0 ? words * 360 : static_cast<int>(argText.size()) * 55;
        return std::clamp(baseMs + pauseMs + 220, 900, 45000) / 1000.0;
    }

    bool SpeakerManager::runOnGameThread(std::function<void()> argWork) {
        // The promise is shared with the task, so a task that runs after the timeout still has it.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return false;
        }
        auto done = std::make_shared<std::promise<void>>();
        auto future = done->get_future();
        tasks->AddTask([done, work = std::move(argWork)]() {
            work();
            done->set_value();
        });
        return future.wait_for(GAME_THREAD_TIMEOUT) == std::future_status::ready;
    }
}
