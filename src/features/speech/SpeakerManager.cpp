// SpeakerManager implementation. The flow of one line (speak) replaces the old plugin's
// DownloadAndPlay: download, begin on the game thread, play, then tick until the line ends.

#include "features/speech/SpeakerManager.h"

#include "features/speech/FacialAnimation.h"

#include "core/Config.h"
#include "core/Text.h"
#include "net/ApiClient.h"
#include "skyrim/Subtitles.h"
#include "ui/ChatView.h"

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
        // Bounded: a flood of lines is refused and logged, never buffered without limit.
        {
            std::lock_guard lock(mutex);
            if (!running || queue.size() >= MAX_QUEUED_LINES) {
                spdlog::warn("speech_line_refused reason={} utterance_id={}", running ? "queue_full" : "not_running", argLine.utteranceId);
                return false;
            }
            queue.push_back(std::move(argLine));
        }
        wakeUp.notify_one();
        return true;
    }

    void SpeakerManager::stopAll() {
        // The worker notices the new generation on its next tick and ends the current line.
        {
            std::lock_guard lock(mutex);
            queue.clear();
        }
        ++stopGeneration;
        AudioManager::get().stop();
    }

    void SpeakerManager::run() {
        // A line that throws is logged and skipped; the worker keeps serving the queue.
        while (true) {
            SpeechLine line;
            {
                std::unique_lock lock(mutex);
                wakeUp.wait(lock, [this]() { return !queue.empty(); });
                line = std::move(queue.front());
                queue.pop_front();
            }
            try {
                speak(line);
            } catch (const std::exception& argError) {
                spdlog::error("speech_line_failed utterance_id={} error={}", line.utteranceId, argError.what());
                AudioManager::get().stop();
            }
        }
    }

    void SpeakerManager::speak(const SpeechLine& argLine) {
        // 1. Download the audio (a failed download falls back to timed subtitles, as before).
        // 2. Begin on the game thread: subtitle and expression; skip the line if the speaker is gone.
        // 3. Play and tick: each tick moves the mouth and reads positions, pause and speaker state.
        // 4. End: close the mouth and stop the audio.
        const auto  generation = stopGeneration.load();
        const auto& audio = Config::get().audio;
        const auto  wav = download(argLine);
        // The task gets its own copy of the line and result, because it may run after a timeout.
        auto began = std::make_shared<std::atomic<bool>>(false);
        if (!runOnGameThread([began, line = argLine]() { *began = beginOnGameThread(line); })) {
            spdlog::warn("speech_line_skipped reason=game_thread_timeout utterance_id={}", argLine.utteranceId);
            report(argLine, SpeechOutcome::SKIPPED);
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
        // Better Facial Animations, when enabled and installed (flat Skyrim only), gets a copy of the WAV
        // before playback. Our own lip sync keeps writing until BFA reports it is animating, and takes
        // over again if BFA stops early. The FacialLine is only touched in game-thread tasks.
        auto facial = std::make_shared<FacialLine>();
        if (wav && moveMouth && profile == LipSync::Profile::FLAT && Config::get().lipSync.betterFacialAnimations) {
            const auto prepareSpeaker = argLine.speakerId;
            runOnGameThread([facial, prepareSpeaker, wav]() {
                if (auto* actor = speakerActor(prepareSpeaker)) {
                    FacialAnimation::prepare(*facial, actor->GetFormID(), wav->fileBytes());
                }
            });
        }

        const auto lineId = wav ? player.play(wav, volume) : 0;
        spdlog::info("speech_line_started utterance_id={} speaker={:08X} audio={} duration={:.2f}", argLine.utteranceId, argLine.speakerId, wav != nullptr,
            duration);

        // Line time excludes paused stretches; it drives the mouth and the end of the line.
        const auto tick = std::chrono::microseconds(static_cast<long long>(Config::get().lipSync.resolutionMicroseconds));
        auto       state = std::make_shared<TickState>();
        auto       lastTick = std::chrono::steady_clock::now();
        double     lineSeconds = 0;
        bool       paused = false;
        bool       aborted = false;
        while (lineSeconds < speakingSeconds + TRAILING_SECONDS) {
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
            if (stopGeneration.load() != generation || (hasSnapshot && snapshot.speakerGone)) {
                aborted = true;
                break;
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
                if (lineId && player.playingId() != lineId && lineSeconds > TRAILING_SECONDS) {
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
                const bool writeMouth = moveMouth && !paused;
                const auto audioSeconds = lineId ? player.elapsedSeconds() : lineSeconds;
                tasks->AddTask([state, speakerId, writeMouth, frame, facial, audioSeconds]() {
                    // BFA follows the audio clock; while it animates, our own mouth frames are not written.
                    if (facial->utterance != 0) {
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

        // Close the mouth, hand the face back to the engine and take the line's subtitle off the screen.
        const auto speakerId = argLine.speakerId;
        runOnGameThread([speakerId, moveMouth, facial, aborted]() {
            // BFA hands the face back to the engine when its utterance ends.
            FacialAnimation::end(*facial, !aborted);
            auto* actor = speakerActor(speakerId);
            if (!actor) {
                return;
            }
            Subtitles::clear(actor);
            if (moveMouth) {
                actor->GetActorRuntimeData().voiceTimer = 0.0f;
                if (auto* face = actor->GetFaceGenAnimationData()) {
                    LipSync::reset(*face);
                }
            }
        });
        if (lineId && player.playingId() == lineId) {
            player.stop();
        }
        spdlog::info("speech_line_ended message_id={} request_id={} chain_id={} aborted={}", argLine.messageId, argLine.requestId, argLine.chainId, aborted);
        report(argLine, aborted ? SpeechOutcome::INTERRUPTED : SpeechOutcome::SPOKEN);
    }

    void SpeakerManager::report(const SpeechLine& argLine, SpeechOutcome argOutcome) {
        // A failing callback must not stop the worker from serving the next line.
        if (!argLine.onEnded) {
            return;
        }
        try {
            argLine.onEnded(argOutcome);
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

    bool SpeakerManager::beginOnGameThread(const SpeechLine& argLine) {
        // Subtitle and expression; the actor must be loaded and alive to speak.
        auto* actor = speakerActor(argLine.speakerId);
        if (!actor || !actor->Is3DLoaded() || actor->IsDead()) {
            return false;
        }
        Subtitles::show(actor, argLine.subtitle.empty() ? argLine.text : argLine.subtitle);
        ChatView::addLine(argLine.speakerId == SpeechLine::NARRATOR_ID ? std::string("Narrator") : Text::from(actor->GetDisplayFullName()),
            argLine.subtitle.empty() ? argLine.text : argLine.subtitle, "npc");

        // Muting the vanilla voice needs the NullVoiceType form from the CHIM plugin file, which does
        // not exist yet. The old plugin did, for NPCs only:
        //   actor->GetActorBase()->voiceType = nullVoiceType;
        // Head tracking and the talking animation (old Papyrus AIAgentAIMind.FakeDialogue and
        // FakeDialogueWith, towards argLine.listenerId) are left for later, with the new scripts.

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
