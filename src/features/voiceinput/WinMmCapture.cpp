// PCM16 mono16k capture on the worker; incomplete driver cleanup never frees queued/prepared buffers.
#include "features/voiceinput/WinMmCapture.h"
#include <array>
#include <memory>
#include <algorithm>
#include <stdexcept>
#include <optional>

namespace chim {
    struct WinMmCapture::Device {
        HWAVEIN handle = nullptr;
        HANDLE event = nullptr;
        std::array<std::array<char, 3200>, 4> bytes{};
        std::array<WAVEHDR, 4> headers{};
        std::array<bool, 4> prepared{};
    };

    // Immutable function table allows fake driver calls without opening a real device.
    WinMmCapture::WinMmCapture(WaveInputApi argApi, Now argNow) : api(argApi), now(std::move(argNow)) {}

    // Deliberately preserve an unsafe driver's storage/event/handle until OS process cleanup.
    WinMmCapture::~WinMmCapture() {
        // quarantine is bounded to one Device; freeing it while still driver-owned would be unsafe.
    }

    // Even a failed stop requires reset/drain; no buffer is freed while prepared or queued.
    // Any uncertain ownership leaves the whole Device allocated and blocks reuse.
    bool WinMmCapture::finish(Device& device) {
        bool safe = true;
        if (device.handle) {
            const auto stopped = api.stop(device.handle);
            const auto reset = api.reset(device.handle);
            safe = stopped == MMSYSERR_NOERROR && reset == MMSYSERR_NOERROR;
            const auto deadline = now() + std::chrono::seconds(2);
            for (;;) {
                const bool queued = std::any_of(device.headers.begin(), device.headers.end(), [](const WAVEHDR& header) {
                    return (header.dwFlags & WHDR_INQUEUE) != 0;
                });
                if (!queued) {
                    break;
                }
                if (reset != MMSYSERR_NOERROR || now() >= deadline) {
                    return false;
                }
                const auto waited = WaitForSingleObject(device.event, 20);
                if (waited != WAIT_OBJECT_0 && waited != WAIT_TIMEOUT) {
                    return false;
                }
            }
            for (std::size_t i = 0; i < device.headers.size(); ++i) {
                if (device.prepared[i]) {
                    if (api.unprepare(device.handle, &device.headers[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR) {
                        device.prepared[i] = false;
                    } else {
                        safe = false;
                    }
                }
            }
            if (std::any_of(device.prepared.begin(), device.prepared.end(), [](bool value) { return value; })) {
                return false;
            }
            if (api.close(device.handle) != MMSYSERR_NOERROR) {
                return false;
            }
            device.handle = nullptr;
        }
        if (device.event) {
            if (!CloseHandle(device.event)) {
                return false;
            }
            device.event = nullptr;
        }
        return safe;
    }

    // Deliberate PTT uses the same device path without automatic energy or silence rules.
    CaptureResult WinMmCapture::record(const std::atomic<bool>& release, const std::atomic<bool>& cancel,
        const std::atomic<std::int64_t>& releaseNs, const std::function<void()>& started) {
        return recordPolicy(release, cancel, releaseNs, started, nullptr, {});
    }

    // Automatic capture has no synthetic key-up; only a complete bounded segment may be returned.
    CaptureResult WinMmCapture::recordAutomatic(const AutomaticCapturePolicy& policy, const std::atomic<bool>& cancel,
        const std::function<void(bool)>& progress) {
        const std::atomic<bool> release{false};
        const std::atomic<std::int64_t> releaseNs{0};
        return recordPolicy(release, cancel, releaseNs, [&]() { progress(false); }, &policy, progress);
    }

    // Capture resources live until positively released, or transfer to quarantine on failure.
    // Both modes execute this function on the one existing input worker.
    CaptureResult WinMmCapture::recordPolicy(const std::atomic<bool>& release, const std::atomic<bool>& cancel,
        const std::atomic<std::int64_t>& releaseNs, const std::function<void()>& started,
        const AutomaticCapturePolicy* automatic, const std::function<void(bool)>& progress) {
        CaptureResult result;
        if (automatic && (!automatic->valid() || now() >= automatic->deadline || automatic->deadline - now() > std::chrono::seconds(120))) {
            result.reason = "automatic_capture_unavailable";
            return result;
        }
        if (quarantine) {
            result.reason = "device_cleanup_failed";
            result.cleanupBlocked = true;
            return result;
        }
        auto device = std::make_unique<Device>();
        try {
            std::optional<AutomaticSegment> segment;
            if (automatic) { segment.emplace(*automatic); }
            device->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!device->event) {
                throw std::runtime_error("device_unavailable");
            }
            WAVEFORMATEX format{};
            format.wFormatTag = WAVE_FORMAT_PCM;
            format.nChannels = 1;
            format.nSamplesPerSec = 16000;
            format.nAvgBytesPerSec = 32000;
            format.nBlockAlign = 2;
            format.wBitsPerSample = 16;
            if (api.open(&device->handle, WAVE_MAPPER, &format, reinterpret_cast<DWORD_PTR>(device->event), 0,
                CALLBACK_EVENT | WAVE_FORMAT_DIRECT) != MMSYSERR_NOERROR) {
                throw std::runtime_error("device_unavailable");
            }
            for (std::size_t i = 0; i < device->headers.size(); ++i) {
                auto& header = device->headers[i];
                header.lpData = device->bytes[i].data();
                header.dwBufferLength = static_cast<DWORD>(device->bytes[i].size());
                if (api.prepare(device->handle, &header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                    throw std::runtime_error("device_unavailable");
                }
                device->prepared[i] = true;
                if (api.add(device->handle, &header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                    throw std::runtime_error("device_unavailable");
                }
            }
            if (release || cancel) {
                throw std::runtime_error(cancel ? "cancelled" : "short_capture");
            }
            if (automatic && now() >= automatic->deadline) { throw std::runtime_error("arm_expired"); }
            if (api.start(device->handle) != MMSYSERR_NOERROR) {
                throw std::runtime_error("device_unavailable");
            }
            const auto began = now();
            started();
            if (!automatic) { result.pcm.reserve(960000); }
            std::optional<std::chrono::steady_clock::time_point> automaticBegan;
            std::size_t next = 0;
            while (!release && !cancel && !result.automaticComplete) {
                if (automatic && now() >= automatic->deadline) { throw std::runtime_error("arm_expired"); }
                if (automatic && !automaticBegan && now() - began >= std::chrono::seconds(15)) { throw std::runtime_error("no_activity"); }
                if ((!automatic && now() - began >= std::chrono::seconds(30))
                    || (automaticBegan && now() - *automaticBegan >= std::chrono::seconds(10))) {
                    throw std::runtime_error("recording_limit");
                }
                const auto waited = WaitForSingleObject(device->event, 20);
                if (waited != WAIT_OBJECT_0 && waited != WAIT_TIMEOUT) {
                    throw std::runtime_error("device_unavailable");
                }
                while (device->headers[next].dwFlags & WHDR_DONE) {
                    auto& header = device->headers[next];
                    if (header.dwBytesRecorded > header.dwBufferLength || header.dwBytesRecorded % 2 != 0
                        || result.pcm.size() + header.dwBytesRecorded >= 960000) {
                        throw std::runtime_error("recording_limit");
                    }
                    if (segment && header.dwBytesRecorded != 0) {
                        const auto before = segment->state();
                        const auto state = segment->push(reinterpret_cast<const std::uint8_t*>(header.lpData), header.dwBytesRecorded);
                        if (state == AutomaticSegment::State::LIMIT) { throw std::runtime_error("recording_limit"); }
                        if (state == AutomaticSegment::State::INVALID) { throw std::runtime_error("invalid_audio"); }
                        if (state == AutomaticSegment::State::RECORDING && before != state) {
                            automaticBegan = now() - std::chrono::milliseconds(200);
                            progress(true);
                        } else if (state == AutomaticSegment::State::LISTENING && before != state) {
                            automaticBegan.reset();
                            progress(false);
                        } else if (state == AutomaticSegment::State::COMPLETE) {
                            result.pcm = segment->take();
                            result.automaticComplete = true;
                        }
                    } else if (!segment) {
                        result.pcm.insert(result.pcm.end(), reinterpret_cast<std::uint8_t*>(header.lpData),
                            reinterpret_cast<std::uint8_t*>(header.lpData) + header.dwBytesRecorded);
                    }
                    header.dwBytesRecorded = 0;
                    if (release || cancel || result.automaticComplete) {
                        break;
                    }
                    if (api.add(device->handle, &header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                        throw std::runtime_error("device_unavailable");
                    }
                    next = (next + 1) % device->headers.size();
                }
            }
            if (cancel) {
                throw std::runtime_error("cancelled");
            }
            // Reset returns the partial final buffers; trim by the latched release time, not delayed worker wakeup.
            if (api.stop(device->handle) != MMSYSERR_NOERROR || api.reset(device->handle) != MMSYSERR_NOERROR) {
                throw std::runtime_error("device_unavailable");
            }
            if (!automatic) {
                for (std::size_t count = 0; count < device->headers.size(); ++count) {
                    auto& header = device->headers[(next + count) % device->headers.size()];
                    if ((header.dwFlags & WHDR_INQUEUE) || !(header.dwFlags & WHDR_DONE)) {
                        continue;
                    }
                    if (header.dwBytesRecorded > header.dwBufferLength || header.dwBytesRecorded % 2 != 0
                        || result.pcm.size() + header.dwBytesRecorded >= 960000) {
                        throw std::runtime_error("recording_limit");
                    }
                    result.pcm.insert(result.pcm.end(), reinterpret_cast<std::uint8_t*>(header.lpData),
                        reinterpret_cast<std::uint8_t*>(header.lpData) + header.dwBytesRecorded);
                }
                const auto beginNs = std::chrono::duration_cast<std::chrono::nanoseconds>(began.time_since_epoch()).count();
                const auto duration = (std::max)(std::int64_t(0), releaseNs.load() - beginNs);
                const auto cap = static_cast<std::size_t>((std::min)(std::int64_t(960000), duration / 1000000 * 32)) & ~std::size_t(1);
                if (result.pcm.size() > cap) {
                    result.pcm.resize(cap);
                }
            }
        } catch (const std::exception& error) {
            const std::string reason = error.what();
            result.reason = reason == "cancelled" || reason == "short_capture" || reason == "recording_limit"
                || reason == "no_activity" || reason == "arm_expired" || reason == "invalid_audio"
                ? reason : "device_unavailable";
            result.pcm.clear();
            result.automaticComplete = false;
        } catch (...) {
            result.reason = "device_unavailable";
            result.pcm.clear();
            result.automaticComplete = false;
        }
        if (!finish(*device)) {
            result.pcm.clear();
            result.automaticComplete = false;
            result.reason = "device_cleanup_failed";
            result.cleanupBlocked = true;
            quarantine = device.release();
        }
        return result;
    }
}
