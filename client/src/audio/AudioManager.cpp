// AudioManager implementation. Every XAudio2 and X3DAudio call happens in run(), on the audio
// thread, so the old plugin's voice mutex and its try_lock workarounds are not needed.

#include "audio/AudioManager.h"

#include <spdlog/spdlog.h>

#include <objbase.h>
#include <x3daudio.h>
#include <xaudio2.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace chim {
    namespace {
        // XAudio callbacks record facts only. The audio worker owns all voice calls.
        struct VoiceCompletion final : IXAudio2VoiceCallback {
            std::atomic<bool> ended{false};
            std::atomic<bool> failed{false};

            void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) override {}
            void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() override {}
            void STDMETHODCALLTYPE OnBufferStart(void*) override {}
            void STDMETHODCALLTYPE OnBufferEnd(void*) override {}
            void STDMETHODCALLTYPE OnLoopEnd(void*) override {}

            // The end-of-stream marker distinguishes a full stream from a flushed buffer.
            void STDMETHODCALLTYPE OnStreamEnd() override { ended = true; }
            void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT) override { failed = true; }
        };

        // A critical engine error disqualifies output for this engine's remaining lifetime.
        struct EngineCompletion final : IXAudio2EngineCallback {
            std::atomic<bool> failed{false};

            void STDMETHODCALLTYPE OnProcessingPassStart() override {}
            void STDMETHODCALLTYPE OnProcessingPassEnd() override {}
            void STDMETHODCALLTYPE OnCriticalError(HRESULT) override { failed = true; }
        };
    }

    AudioManager& AudioManager::get() {
        // Heap allocated and never deleted, so no destructor joins the thread at process exit.
        static auto* instance = new AudioManager();
        return *instance;
    }

    bool AudioManager::start(float argDistanceScaler, bool argRecoverOutput) {
        // Only stores settings and starts the thread; the device is opened on the thread itself.
        std::lock_guard lock(mutex);
        if (started) {
            return true;
        }
        distanceScaler = argDistanceScaler;
        try {
            worker = std::thread(&AudioManager::run, this, argRecoverOutput);
        } catch (const std::system_error& argError) {
            spdlog::error("audio_disabled reason=thread_start_failed code={}", argError.code().value());
            return false;
        }
        started = true;
        return true;
    }

    std::uint64_t AudioManager::play(std::shared_ptr<const WavData> argWav, float argVolume, bool argTrackOutput, bool argOnlyIdle) {
        // A new line ID tells the audio thread to drop the old voice and build a new one.
        std::lock_guard lock(mutex);
        if (argOnlyIdle && (!initialized || playing.load() || desired.lineId != applied.load())) {
            return 0;
        }
        desired.wav = std::move(argWav);
        desired.lineId = nextLineId++;
        desired.paused = false;
        desired.trackOutput = argTrackOutput;
        desired.volume = std::clamp(argVolume, 0.0f, MAX_VOLUME);
        desired.placement = {};
        desired.placementChanged = true;
        wakeUp.notify_one();
        return desired.lineId;
    }

    void AudioManager::stopIfCurrent(std::uint64_t argId) {
        std::lock_guard lock(mutex);
        if (argId && desired.lineId == argId) {
            desired.wav.reset();
            desired.lineId = nextLineId++;
            wakeUp.notify_one();
        }
    }

    std::uint64_t AudioManager::stop() {
        // An empty line with a new ID releases the voice.
        std::lock_guard lock(mutex);
        desired.wav.reset();
        desired.lineId = nextLineId++;
        wakeUp.notify_one();
        return desired.lineId;
    }

    void AudioManager::setPaused(bool argPaused) {
        // Applied on the next tick.
        std::lock_guard lock(mutex);
        desired.paused = argPaused;
        wakeUp.notify_one();
    }

    void AudioManager::setVolume(float argVolume) {
        // Applied on the next tick, after the fade-in if one is running.
        std::lock_guard lock(mutex);
        desired.volume = std::clamp(argVolume, 0.0f, MAX_VOLUME);
    }

    void AudioManager::setDuck(float argFactor) {
        duck = std::clamp(argFactor, 0.0f, 1.0f);
    }

    void AudioManager::setPlacement(const AudioPlacement& argPlacement) {
        // Only the latest placement matters, so it replaces any one not applied yet.
        std::lock_guard lock(mutex);
        desired.placement = argPlacement;
        desired.placementChanged = true;
    }

    void AudioManager::run(bool argRecoverOutput) {
        // Opens the device, then loops for the whole process (sleeping while nothing plays): copy the desired state, rebuild the
        // voice when the line changes, apply pause, volume (with fade-in) and position, and publish
        // the elapsed time. Without a device the loop still runs and reports nothing playing.
        EngineCompletion engineCompletion;
        VoiceCompletion voiceCompletion;
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IXAudio2*               engine = nullptr;
        IXAudio2MasteringVoice* master = nullptr;
        bool monitorsErrors = false;
        X3DAUDIO_HANDLE positioner{};
        XAUDIO2_VOICE_DETAILS masterDetails{};
        std::vector<float> matrix;
        // Keep device teardown and creation on this worker, after releasing any source voice.
        const auto closeOutput = [&]() {
            initialized = false;
            if (monitorsErrors) {
                engine->UnregisterForCallbacks(&engineCompletion);
                monitorsErrors = false;
            }
            if (master) {
                master->DestroyVoice();
                master = nullptr;
            }
            if (engine) {
                engine->Release();
                engine = nullptr;
            }
            engineCompletion.failed = false;
        };
        const auto openOutput = [&]() {
            if (FAILED(com) || FAILED(XAudio2Create(&engine)) || FAILED(engine->CreateMasteringVoice(&master))) {
                closeOutput();
                return;
            }
            monitorsErrors = SUCCEEDED(engine->RegisterForCallbacks(&engineCompletion));
            DWORD channelMask = 0;
            master->GetVoiceDetails(&masterDetails);
            master->GetChannelMask(&channelMask);
            X3DAudioInitialize(channelMask, X3DAUDIO_SPEED_OF_SOUND, positioner);
            matrix.resize(masterDetails.InputChannels);
            initialized = true;
            spdlog::info("audio_started output_channels={} channel_mask={:08X}", masterDetails.InputChannels, channelMask);
        };
        openOutput();
        if (!master) {
            spdlog::error("audio_disabled reason=xaudio2_init_failed");
        }
        constexpr auto RETRY_DELAY = std::chrono::seconds(2);
        auto nextRetry = std::chrono::steady_clock::now() + RETRY_DELAY;

        // Listener and emitter orientation as in the old plugin, whose heading maths SpeakerManager keeps.
        X3DAUDIO_LISTENER listener{};
        listener.OrientFront = {0.0f, -1.0f, 0.0f};
        listener.OrientTop = {0.0f, 0.0f, 1.0f};
        X3DAUDIO_EMITTER emitter{};
        emitter.ChannelCount = 1;
        emitter.OrientFront = {0.0f, 1.0f, 0.0f};
        emitter.OrientTop = {0.0f, 0.0f, 1.0f};
        emitter.InnerRadiusAngle = X3DAUDIO_PI / 4.0f;
        emitter.CurveDistanceScaler = distanceScaler > 0 ? distanceScaler : 1.0f;

        IXAudio2SourceVoice*           voice = nullptr;
        std::shared_ptr<const WavData> voiceWav;
        std::uint64_t                  voiceId = 0;
        bool                           voicePaused = false;
        float                          appliedVolume = -1.0f;
        bool                           outputEligible = false;
        bool                           outputWasNonzero = false;
        bool                           previousGain = false;
        std::uint64_t                  previousSamples = 0;
        auto                           voiceStarted = std::chrono::steady_clock::now();
        const auto release = [&]() {
            if (voice) {
                voice->Stop(0);
                voice->DestroyVoice();
                voice = nullptr;
            }
            voiceWav.reset();
            playing = 0;
        };

        while (true) {
            if (argRecoverOutput && engineCompletion.failed) {
                // Keep voiceId consumed. An interrupted line must never replay or earn a delivery receipt.
                release();
                closeOutput();
                spdlog::warn("audio_output_lost");
            }
            if (argRecoverOutput && !master && std::chrono::steady_clock::now() >= nextRetry) {
                openOutput();
                nextRetry = std::chrono::steady_clock::now() + RETRY_DELAY;
            }
            Desired wanted;
            {
                // A playing voice ticks every AUDIO_TICK. Only VR checks an idle device for loss.
                std::unique_lock lock(mutex);
                if (voice) {
                    wakeUp.wait_for(lock, AUDIO_TICK);
                } else if (argRecoverOutput) {
                    // Bound idle wakeups even when no endpoint is available.
                    const auto until = master ? std::chrono::steady_clock::now() + RETRY_DELAY : nextRetry;
                    wakeUp.wait_until(lock, until, [this, voiceId]() { return desired.lineId != voiceId; });
                } else {
                    wakeUp.wait(lock, [this, voiceId]() { return desired.lineId != voiceId; });
                }
                if (argRecoverOutput && engineCompletion.failed) {
                    continue;
                }
                wanted = desired;
                desired.placementChanged = false;
            }

            if (wanted.lineId != voiceId) {
                release();
                voiceId = wanted.lineId;
                outputEligible = wanted.trackOutput && monitorsErrors && std::isfinite(wanted.volume) && wanted.volume > 0.0f;
                outputWasNonzero = false;
                previousGain = false;
                previousSamples = 0;
                voiceCompletion.ended = false;
                voiceCompletion.failed = false;
                if (master && wanted.wav) {
                    const auto& format = wanted.wav->format();
                    WAVEFORMATEX header{};
                    std::copy_n(format.data(), std::min(format.size(), sizeof(WAVEFORMATEX)), reinterpret_cast<std::uint8_t*>(&header));
                    const auto* waveFormat = format.size() >= sizeof(WAVEFORMATEX) ? reinterpret_cast<const WAVEFORMATEX*>(format.data()) : &header;
                    if (format.size() < sizeof(WAVEFORMATEX)) {
                        header.cbSize = 0;
                    }
                    XAUDIO2_BUFFER buffer{};
                    buffer.AudioBytes = static_cast<UINT32>(wanted.wav->sampleBytes());
                    buffer.pAudioData = wanted.wav->samples();
                    buffer.Flags = XAUDIO2_END_OF_STREAM;
                    if (SUCCEEDED(engine->CreateSourceVoice(&voice, waveFormat, 0, XAUDIO2_DEFAULT_FREQ_RATIO, &voiceCompletion)) && SUCCEEDED(voice->SubmitSourceBuffer(&buffer)) &&
                        SUCCEEDED(voice->SetVolume(0.0f)) && SUCCEEDED(voice->Start(0))) {
                        voiceWav = wanted.wav;
                        voicePaused = false;
                        appliedVolume = 0.0f;
                        voiceStarted = std::chrono::steady_clock::now();
                        wanted.placementChanged = true;
                        playing = voiceId;
                        elapsed = 0.0;
                    } else {
                        spdlog::error("audio_play_failed line={} channels={} rate={}", voiceId, wanted.wav->channels(), wanted.wav->sampleRate());
                        release();
                    }
                }
                // Published after the voice was rebuilt or released, so a waiting stop sees its result.
                applied = voiceId;
            }
            if (!voice) {
                continue;
            }

            if (wanted.paused != voicePaused) {
                voicePaused = wanted.paused;
                const HRESULT pauseResult = voicePaused ? voice->Stop(XAUDIO2_PLAY_TAILS) : voice->Start(0);
                outputEligible = outputEligible && SUCCEEDED(pauseResult);
                // The fade-in restarts after a pause, so resuming does not click either.
                voiceStarted = std::chrono::steady_clock::now();
            }

            const auto  sinceStart = std::chrono::steady_clock::now() - voiceStarted;
            const float fade = std::min(1.0f, std::chrono::duration<float>(sinceStart).count() / std::chrono::duration<float>(FADE_IN).count());
            // The open mic duck lowers every line without changing its own volume or the output proofs.
            const float volume = wanted.volume * fade * duck.load();
            outputEligible = outputEligible && std::isfinite(wanted.volume) && wanted.volume > 0.0f;
            if (std::abs(volume - appliedVolume) > 0.01f) {
                const HRESULT volumeResult = voice->SetVolume(volume);
                outputEligible = outputEligible && SUCCEEDED(volumeResult);
                if (SUCCEEDED(volumeResult)) {
                    appliedVolume = volume;
                }
            }

            // Only mono voices are positioned; other layouts keep XAudio2's default mix.
            if (wanted.placementChanged && voiceWav->channels() == 1 && !matrix.empty()) {
                const auto& place = wanted.placement;
                emitter.Position = place.centered ? X3DAUDIO_VECTOR{0, 0, 0}
                                                  : X3DAUDIO_VECTOR{place.x / UNITS_PER_METRE, place.y / UNITS_PER_METRE, place.z / UNITS_PER_METRE};
                X3DAUDIO_DSP_SETTINGS dsp{};
                dsp.SrcChannelCount = 1;
                dsp.DstChannelCount = masterDetails.InputChannels;
                dsp.pMatrixCoefficients = matrix.data();
                X3DAudioCalculate(positioner, &listener, &emitter, X3DAUDIO_CALCULATE_MATRIX, &dsp);
                if (distanceScaler <= 0) {
                    // No distance attenuation: keep the direction, scale the loudest channel back to 1.
                    const float loudest = *std::max_element(matrix.begin(), matrix.end());
                    if (loudest > 0.0001f) {
                        for (auto& coefficient : matrix) {
                            coefficient /= loudest;
                        }
                    }
                }
                const HRESULT matrixResult = voice->SetOutputMatrix(master, 1, masterDetails.InputChannels, matrix.data());
                outputEligible = outputEligible && SUCCEEDED(matrixResult) &&
                    std::ranges::any_of(matrix, [](float coefficient) { return std::abs(coefficient) > 0.0001f; });
            }

            XAUDIO2_VOICE_STATE state{};
            voice->GetState(&state);
            // The stream counter may reset at end-of-stream. Qualify only signal observed
            // advancing under gain during a preceding sample interval.
            if (previousGain && !voicePaused && state.SamplesPlayed > previousSamples) {
                if (!outputWasNonzero && voiceWav->hasSignal(previousSamples, state.SamplesPlayed)) {
                    outputWasNonzero = true;
                    outputStarted = voiceId;
                }
            }
            previousGain = !voicePaused && appliedVolume > 0.0f && outputEligible;
            previousSamples = state.SamplesPlayed;
            if (state.BuffersQueued == 0) {
                elapsed = voiceWav->durationSeconds();
                completed = voiceId;
                const bool finished = voiceCompletion.ended.load();
                release();
                std::lock_guard lock(mutex);
                if (finished && outputEligible && outputWasNonzero && !voiceCompletion.failed && !engineCompletion.failed &&
                    desired.lineId == voiceId && desired.volume > 0.0f) {
                    outputCompleted = voiceId;
                }
            } else {
                elapsed = static_cast<double>(state.SamplesPlayed) / voiceWav->sampleRate();
            }
        }
    }
}
