// Open mic. See OpenMic.h. Threads: the listener thread owns the microphone stream and the segmenter;
// the game thread decides whether listening is paused and turns an onset into a push-to-talk take; the
// push-to-talk worker waits for the utterance and uploads it. They share only the state under mutex and
// a few atomics, and the audio never leaves this process except in the take's upload.

#include "features/dialogue/OpenMic.h"

#include "audio/AudioManager.h"
#include "audio/Microphone.h"
#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "features/connection/ServerHandshake.h"
#include "features/dialogue/PushToTalk.h"
#include "features/narrator/NarratorDialogue.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/GameTask.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstring>

namespace chim {
    namespace {
        bool boolean(const nlohmann::json& argBody, const char* argKey, bool argDefault) {
            const auto found = argBody.find(argKey);
            return found != argBody.end() && found->is_boolean() ? found->get<bool>() : argDefault;
        }

        int integer(const nlohmann::json& argBody, const char* argKey, int argDefault, int argLow, int argHigh) {
            const auto found = argBody.find(argKey);
            if (found == argBody.end() || !found->is_number_integer()) {
                return argDefault;
            }
            const auto value = found->get<long long>();
            return value < argLow || value > argHigh ? argDefault : static_cast<int>(value);
        }

        std::optional<int> optionalInteger(const nlohmann::json& argBody, const char* argKey, int argLow, int argHigh) {
            const auto found = argBody.find(argKey);
            if (found == argBody.end() || !found->is_number_integer()) {
                return std::nullopt;
            }
            const auto value = found->get<long long>();
            return value < argLow || value > argHigh ? std::nullopt : std::optional<int>(static_cast<int>(value));
        }

        std::optional<float> optionalNumber(const nlohmann::json& argBody, const char* argKey, float argLow, float argHigh) {
            const auto found = argBody.find(argKey);
            if (found == argBody.end() || !found->is_number()) {
                return std::nullopt;
            }
            const auto value = found->get<float>();
            return value < argLow || value > argHigh ? std::nullopt : std::optional<float>(value);
        }

        // An endpoint ID is printable text of at most 512 bytes; anything else is ignored.
        std::string deviceIdOf(const nlohmann::json& argBody) {
            const auto found = argBody.find("device_id");
            if (found == argBody.end() || !found->is_string()) {
                return {};
            }
            auto id = found->get<std::string>();
            if (id.size() > 512 || std::any_of(id.begin(), id.end(), [](char argChar) { return static_cast<unsigned char>(argChar) < 0x20; })) {
                return {};
            }
            return id;
        }

        const char* nameOf(OpenMic::State argState) {
            switch (argState) {
                case OpenMic::State::MUTED: return "muted";
                case OpenMic::State::PAUSED: return "paused";
                case OpenMic::State::LISTENING: return "listening";
                case OpenMic::State::HEARING: return "hearing";
                case OpenMic::State::TRANSCRIBING: return "transcribing";
                default: return "off";
            }
        }
    }

    OpenMic& OpenMic::get() {
        // Heap allocated and never deleted, so no destructor joins the listener at process exit.
        static auto* instance = new OpenMic();
        return *instance;
    }

    bool OpenMic::start() {
        if (Config::get().voice.openMicKey == 0.0f) {
            spdlog::info("open_mic_disabled reason=no_key");
            return false;
        }
        if (running) {
            return true;
        }
        try {
            worker = std::thread(&OpenMic::run, this);
        } catch (const std::system_error& argError) {
            spdlog::error("open_mic_disabled reason=thread_start_failed code={}", argError.code().value());
            return false;
        }
        running = true;
        spdlog::info("open_mic_ready key={}", Config::get().voice.openMicKey);
        return true;
    }

    void OpenMic::refreshSettings(const char* argReason) {
        if (!running) {
            return;
        }
        if (!ServerHandshake::get().openMic()) {
            onServerLost();
            spdlog::info("open_mic_settings reason={} server_ready=false", argReason);
            return;
        }
        const bool queued = ApiClient::get().get(SETTINGS_PATH, [argReason](const ApiResponse& argResponse) {
            if (!argResponse.withdrawn) {
                get().storeSettings(argResponse, argReason);
            }
        });
        if (!queued) {
            spdlog::debug("open_mic_settings_not_read reason={}", argReason);
        }
    }

    void OpenMic::storeSettings(const ApiResponse& argResponse, const char* argReason) {
        // Every value is checked against the server's documented range; a missing or odd value takes the
        // default, and an answer that is not the open mic settings leaves open mic off.
        Settings next;
        const auto& body = argResponse.body;
        if (argResponse.status == 200 && body.is_object() && body.value("type", std::string()) == "speech.open_mic") {
            next.serverReady = true;
            next.enabled = boolean(body, "enabled", false);
            next.sttReady = boolean(body, "stt_ready", false);
            next.bargeIn = body.value("npc_voice_policy", std::string()) == "barge_in";
            next.pauseInCombat = boolean(body, "pause_in_combat", false);
            next.loudnessSpeechMode = boolean(body, "loudness_speech_mode", false);
            next.deviceId = deviceIdOf(body);
            next.maxPerMinute = integer(body, "max_per_minute", 12, 1, 60);
            next.segmenter.endDelayMs = integer(body, "end_delay_ms", 800, 300, 3000);
            next.segmenter.minSpeechMs = integer(body, "min_speech_ms", 400, 200, 2000);
            next.segmenter.marginDb = optionalInteger(body, "margin_db", 3, 30);
            next.segmenter.noiseFloorDbfs = optionalNumber(body, "noise_floor_dbfs", -120.0f, 0.0f);
            next.segmenter.speechLevelDbfs = optionalNumber(body, "speech_level_dbfs", -120.0f, 0.0f);
        }
        {
            std::lock_guard lock(mutex);
            settings = next;
            ++settingsGeneration;
        }
        wakeUp.notify_all();
        spdlog::info("open_mic_settings reason={} http_status={} server_ready={} enabled={} stt_ready={} barge_in={} end_delay_ms={} min_speech_ms={} "
                     "margin_db={} calibrated={} device={} pause_in_combat={}",
            argReason, argResponse.status, next.serverReady, next.enabled, next.sttReady, next.bargeIn, next.segmenter.endDelayMs,
            next.segmenter.minSpeechMs, next.segmenter.marginDb ? std::to_string(*next.segmenter.marginDb) : "auto",
            next.segmenter.noiseFloorDbfs.has_value() && next.segmenter.speechLevelDbfs.has_value(), next.deviceId.empty() ? "fallback" : "chosen",
            next.pauseInCombat);
    }

    void OpenMic::onServerLost() {
        {
            std::lock_guard lock(mutex);
            if (!settings.serverReady) {
                return;
            }
            settings.serverReady = false;
            ++settingsGeneration;
        }
        wakeUp.notify_all();
        spdlog::info("open_mic_stopped reason=server_lost");
    }

    bool OpenMic::wantedLocked() const {
        return settings.serverReady && settings.enabled && settings.sttReady && !muted;
    }

    bool OpenMic::listening() const {
        const auto current = static_cast<State>(state.load());
        return current == State::LISTENING || current == State::HEARING;
    }

    bool OpenMic::bargeIn() const {
        std::lock_guard lock(mutex);
        return settings.bargeIn;
    }

    const char* OpenMic::stateName() const {
        return nameOf(static_cast<State>(state.load()));
    }

    void OpenMic::toggleMute() {
        bool        nowMuted = false;
        std::string offReason;
        {
            std::lock_guard lock(mutex);
            if (!settings.serverReady) {
                offReason = "Open mic needs a CHIM server that supports it.";
            } else if (!settings.enabled) {
                offReason = "Open mic is off in the CHIM server settings (Settings > Models > Speech input).";
            } else if (!settings.sttReady) {
                offReason = "Open mic needs a speech-to-text connector in the CHIM server settings.";
            }
            if (offReason.empty()) {
                muted = !muted;
                nowMuted = muted;
                ++settingsGeneration;
            }
        }
        wakeUp.notify_all();
        if (!offReason.empty()) {
            RE::DebugNotification(("CHIM: " + offReason).c_str(), nullptr, false);
            return;
        }
        if (nowMuted) {
            // A take already listening for this utterance is dropped with it.
            PushToTalk::get().cancelOpenMic("muted");
        }
        spdlog::info("open_mic_muted value={}", nowMuted);
        RE::DebugNotification(nowMuted ? "CHIM: Open mic muted." : "CHIM: Open mic listening.", nullptr, false);
    }

    void OpenMic::notice(const std::string& argText) {
        {
            std::lock_guard lock(mutex);
            const auto now = std::chrono::steady_clock::now();
            if (argText == lastNotice && now - lastNoticeAt < NOTICE_INTERVAL) {
                return;
            }
            lastNotice = argText;
            lastNoticeAt = now;
        }
        if (const auto* tasks = SKSE::GetTaskInterface()) {
            GameTask::add(tasks, [text = "CHIM: " + argText]() { RE::DebugNotification(text.c_str(), nullptr, false); });
        }
    }

    void OpenMic::run() {
        // While wanted: open the microphone once and stream it until open mic is no longer wanted, the chosen
        // device changes, or the device fails (then wait RETRY_DELAY and try again).
        while (true) {
            std::string device;
            {
                std::unique_lock lock(mutex);
                wakeUp.wait(lock, [this]() { return wantedLocked(); });
                device = settings.deviceId.empty() ? Config::get().voice.microphoneDeviceId : settings.deviceId;
                segmenter.configure(settings.segmenter);
                appliedGeneration = settingsGeneration;
            }
            segmenter.reset();
            npcAudioUntil = {};
            streaming = true;
            spdlog::info("open_mic_listening device={}", device.empty() ? "default" : "chosen");
            const auto error = Microphone::stream(
                device, [this](const std::int16_t* argSamples, std::size_t argCount) { onSamples(argSamples, argCount); },
                [this, &device]() {
                    std::lock_guard lock(mutex);
                    const auto& wantedDevice = settings.deviceId.empty() ? Config::get().voice.microphoneDeviceId : settings.deviceId;
                    return wantedLocked() && wantedDevice == device;
                });
            streaming = false;
            {
                std::lock_guard lock(mutex);
                // An utterance cut off by the stop is never sent.
                if (onsetId != 0) {
                    discardedId = onsetId;
                    onsetId = 0;
                }
            }
            wakeUp.notify_all();
            if (!error.empty()) {
                spdlog::warn("open_mic_microphone_failed");
                notice("Open mic: " + error);
                std::unique_lock lock(mutex);
                wakeUp.wait_for(lock, RETRY_DELAY, [this]() { return !wantedLocked(); });
            }
        }
    }

    void OpenMic::onSamples(const std::int16_t* argSamples, std::size_t argCount) {
        bool bargeInAllowed = false;
        {
            std::lock_guard lock(mutex);
            if (appliedGeneration != settingsGeneration) {
                segmenter.configure(settings.segmenter);
                appliedGeneration = settingsGeneration;
            }
            bargeInAllowed = settings.bargeIn;
        }
        const auto now = std::chrono::steady_clock::now();
        if (AudioManager::get().playingId() != 0) {
            npcAudioUntil = now + NPC_TAIL;
        }
        const bool npcSpeaking = now < npcAudioUntil;
        // Plain Win32, safe here: a game in the background never starts an utterance.
        // While an open mic take is still in progress (until its line is delivered) nothing new starts, so a
        // later utterance can never replace a line that was heard but not yet sent.
        const bool gated = paused.load() || takeBusy.load() || transcribing.load() != 0 || !PushToTalk::gameInForeground() ||
                           (npcSpeaking && !bargeInAllowed);
        segmenter.push(argSamples, argCount, gated, npcSpeaking && bargeInAllowed);

        for (auto event = segmenter.takeEvent(); event != SpeechSegmenter::Event::NONE; event = segmenter.takeEvent()) {
            if (event == SpeechSegmenter::Event::ONSET) {
                std::lock_guard lock(mutex);
                onsetId = ++nextUtterance;
                onsetAt = now;
                onsetClaimed = false;
                // Only speech over an NPC (barge-in) starts its take at the onset; any other utterance starts its
                // take when it has ended and passed every check, so a cough never cancels anything.
                onsetStrict = npcSpeaking && bargeInAllowed;
                spdlog::info("open_mic_onset utterance={} level_dbfs={:.1f} floor_dbfs={:.1f} margin_db={:.1f} npc_speaking={}", onsetId,
                    segmenter.levelDbfs(), segmenter.noiseFloorDbfs(), segmenter.marginDb(), npcSpeaking);
                continue;
            }
            if (event == SpeechSegmenter::Event::DISCARDED) {
                {
                    std::lock_guard lock(mutex);
                    spdlog::info("open_mic_discarded utterance={} reason=too_little_speech", onsetId);
                    discardedId = onsetId;
                    onsetId = 0;
                }
                wakeUp.notify_all();
                continue;
            }
            auto utterance = segmenter.takeUtterance();
            if (!utterance) {
                continue;
            }
            OpenMicUtterance finished;
            std::string      bytes(utterance->samples.size() * sizeof(std::int16_t), '\0');
            std::memcpy(bytes.data(), utterance->samples.data(), bytes.size());
            finished.wav = Microphone::wavFile(bytes);
            finished.seconds = static_cast<double>(utterance->samples.size()) / SpeechSegmenter::SAMPLE_RATE;
            finished.speechMs = utterance->speechMs;
            finished.speechDbfs = utterance->speechDbfs;
            finished.peak = utterance->peak;
            finished.reachedLimit = utterance->reachedLimit;
            {
                std::lock_guard lock(mutex);
                spdlog::info("open_mic_utterance utterance={} seconds={:.2f} speech_ms={} speech_dbfs={:.1f} peak={} limit={}", onsetId, finished.seconds,
                    finished.speechMs, finished.speechDbfs, finished.peak, finished.reachedLimit);
                finishedId = onsetId;
                finishedAt = now;
                // A barge-in take is already waiting for it (or was refused); anything else is offered to the game thread.
                finishedClaimed = onsetClaimed;
                finishedUtterance = std::move(finished);
                onsetId = 0;
            }
            wakeUp.notify_all();
        }
    }

    std::optional<OpenMicUtterance> OpenMic::awaitUtterance(std::uint64_t argId, const std::function<bool()>& argStill) {
        // Polls argStill every 50 ms so a cancelled take stops waiting quickly.
        const auto       deadline = std::chrono::steady_clock::now() + UTTERANCE_WAIT;
        std::unique_lock lock(mutex);
        while (std::chrono::steady_clock::now() < deadline) {
            if (finishedId == argId && finishedUtterance) {
                auto utterance = std::move(finishedUtterance);
                finishedUtterance.reset();
                return utterance;
            }
            if (discardedId == argId || (onsetId != argId && finishedId != argId)) {
                return std::nullopt;
            }
            lock.unlock();
            const bool still = argStill();
            lock.lock();
            if (!still) {
                return std::nullopt;
            }
            wakeUp.wait_for(lock, std::chrono::milliseconds(50));
        }
        spdlog::warn("open_mic_discarded utterance={} reason=wait_timeout", argId);
        return std::nullopt;
    }

    void OpenMic::setTranscribing(std::uint64_t argId, bool argTranscribing) {
        if (argTranscribing) {
            transcribing = argId;
        } else {
            auto expected = argId;
            transcribing.compare_exchange_strong(expected, 0);
        }
    }

    void OpenMic::onGameMenuOpened() {
        // The player update stops behind a pausing menu, so the pause is raised here; the next update
        // works it out again.
        paused = true;
    }

    void OpenMic::onInputPoll() {
        if (!running || !ActorCondition::onMainThread()) {
            return;
        }
        bool on = false;
        bool isMuted = false;
        bool pauseInCombat = false;
        bool bargeInAllowed = false;
        {
            std::lock_guard lock(mutex);
            on = settings.serverReady && settings.enabled && settings.sttReady;
            isMuted = muted;
            pauseInCombat = settings.pauseInCombat;
            bargeInAllowed = settings.bargeIn;
        }
        if (!on || isMuted) {
            paused = true;
            state = static_cast<int>(on ? State::MUTED : State::OFF);
            return;
        }

        auto*       player = RE::PlayerCharacter::GetSingleton();
        const auto* main = RE::Main::GetSingleton();
        const auto  epoch = LoadEpoch::ready();
        const auto  session = LoadEpoch::sessionOf(epoch);
        const bool  pausedNow = epoch == 0 || !player || PushToTalk::inputBlocked() || !PushToTalk::gameInForeground() || (main && !main->gameActive) ||
                               (pauseInCombat && player->IsInCombat()) || (session && NarratorDialogue::isTarget(*session)) ||
                               PushToTalk::get().keyTakeActive();
        paused = pausedNow;

        takeBusy = PushToTalk::get().openMicTakeActive();
        std::uint64_t claim = 0;
        bool          stale = false;
        bool          atOnset = false;
        {
            std::lock_guard lock(mutex);
            const auto now = std::chrono::steady_clock::now();
            if (onsetId != 0 && !onsetClaimed && onsetStrict) {
                claim = onsetId;
                onsetClaimed = true;
                atOnset = true;
                stale = now - onsetAt > ONSET_TIMEOUT;
            } else if (finishedId != 0 && !finishedClaimed && finishedUtterance) {
                claim = finishedId;
                finishedClaimed = true;
                stale = now - finishedAt > ONSET_TIMEOUT;
            }
        }
        if (claim != 0) {
            const char* refused = nullptr;
            if (pausedNow) {
                refused = "paused";
            } else if (stale) {
                refused = "late";
            } else if (!PushToTalk::get().startOpenMicTake(claim)) {
                refused = "no_take";
            }
            if (refused) {
                spdlog::info("open_mic_onset_refused utterance={} reason={} at_onset={}", claim, refused, atOnset);
                std::lock_guard lock(mutex);
                discardedId = claim;
                if (finishedId == claim) {
                    finishedUtterance.reset();
                }
            }
        }

        State next = State::LISTENING;
        bool  hearing = false;
        {
            std::lock_guard lock(mutex);
            hearing = onsetId != 0 && discardedId != onsetId;
        }
        if (transcribing.load() != 0 || takeBusy.load()) {
            next = State::TRANSCRIBING;
        } else if (hearing) {
            next = State::HEARING;
        } else if (pausedNow || !streaming.load() || (AudioManager::get().playingId() != 0 && !bargeInAllowed)) {
            next = State::PAUSED;
        }
        state = static_cast<int>(next);
    }
}
