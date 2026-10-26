// Narrow WinMM device adapter with an injectable API table for offline buffer-lifetime checks.
#pragma once
#include "features/voiceinput/VoiceInput.h"
#include <Windows.h>
#include <mmsystem.h>

namespace chim {
    struct WaveInputApi {
        decltype(&waveInOpen) open = &waveInOpen;
        decltype(&waveInPrepareHeader) prepare = &waveInPrepareHeader;
        decltype(&waveInAddBuffer) add = &waveInAddBuffer;
        decltype(&waveInStart) start = &waveInStart;
        decltype(&waveInStop) stop = &waveInStop;
        decltype(&waveInReset) reset = &waveInReset;
        decltype(&waveInUnprepareHeader) unprepare = &waveInUnprepareHeader;
        decltype(&waveInClose) close = &waveInClose;
    };

    class WinMmCapture final : public AudioCapture {
    public:
        // Construction stores function pointers only; no device/event is opened until record().
        using Now = std::function<std::chrono::steady_clock::time_point()>;
        explicit WinMmCapture(WaveInputApi argApi = {}, Now argNow = []() { return std::chrono::steady_clock::now(); });
        // A failed driver teardown is quarantined until process exit, never freed beneath the driver.
        ~WinMmCapture() override;
        // The single VoiceInput worker owns every WinMM call and all buffers.
        CaptureResult record(const std::atomic<bool>& argRelease, const std::atomic<bool>& argCancel,
            const std::atomic<std::int64_t>& argReleaseNs, const std::function<void()>& argStarted) override;
        // Same worker and device ring as PTT; energy segmentation is local and cannot choose a provider.
        CaptureResult recordAutomatic(const AutomaticCapturePolicy& argPolicy, const std::atomic<bool>& argCancel,
            const std::function<void(bool)>& argProgress) override;

    private:
        struct Device;
        // Both modes share one checked open/capture/drain/close path; no parallel monitor exists.
        CaptureResult recordPolicy(const std::atomic<bool>& argRelease, const std::atomic<bool>& argCancel,
            const std::atomic<std::int64_t>& argReleaseNs, const std::function<void()>& argStarted,
            const AutomaticCapturePolicy* argAutomatic, const std::function<void(bool)>& argProgress);
        // Stops/resets/unprepares/closes in order, preserving storage if any driver ownership is uncertain.
        bool finish(Device& argDevice);
        WaveInputApi api;
        Now now;
        Device* quarantine = nullptr;
    };
}
