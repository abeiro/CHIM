// Microphone implementation. WASAPI runs in shared mode with Windows converting the device format
// (AUTOCONVERTPCM), so any microphone arrives as 16 kHz mono 16-bit; only the Windows SDK is used.

#include "audio/Microphone.h"

#include <spdlog/spdlog.h>

#include <Windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
// initguid.h first makes this file define PKEY_Device_FriendlyName instead of only declaring it.
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace chim {
    namespace {
        using Microsoft::WRL::ComPtr;

        // Initializes COM on the recording thread for one take and undoes it when the take ends.
        class ComScope {
        public:
            // Multithreaded apartment: the recording thread has no window or message loop.
            ComScope() : result(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}

            // Only a successful CoInitializeEx is paired with CoUninitialize.
            ~ComScope() {
                if (SUCCEEDED(result)) {
                    CoUninitialize();
                }
            }

            ComScope(const ComScope&) = delete;
            ComScope& operator=(const ComScope&) = delete;

            // A thread that already uses COM in the other mode can still use WASAPI.
            bool usable() const { return SUCCEEDED(result) || result == RPC_E_CHANGED_MODE; }

        private:
            HRESULT result;
        };

        // Stops the capture stream on every way out of record(); the COM objects release themselves.
        class StopOnExit {
        public:
            // Keeps the started client; it outlives this guard in record().
            explicit StopOnExit(IAudioClient* argClient) : client(argClient) {}

            // Stop() on a stream that already failed is harmless.
            ~StopOnExit() { client->Stop(); }

            StopOnExit(const StopOnExit&) = delete;
            StopOnExit& operator=(const StopOnExit&) = delete;

        private:
            IAudioClient* client;
        };

        // argText (UTF-16 from Windows) as UTF-8; empty when it cannot be converted.
        std::string toUtf8(const wchar_t* argText) {
            const int bytes = argText ? WideCharToMultiByte(CP_UTF8, 0, argText, -1, nullptr, 0, nullptr, nullptr) : 0;
            if (bytes <= 1) {
                return {};
            }
            std::string text(static_cast<std::size_t>(bytes), '\0');
            WideCharToMultiByte(CP_UTF8, 0, argText, -1, text.data(), bytes, nullptr, nullptr);
            text.resize(static_cast<std::size_t>(bytes - 1));
            return text;
        }

        // Logs which device Windows gave as the default recording device: its name and endpoint ID as
        // Windows reports them. Diagnostic only; a property that cannot be read is logged as unknown.
        void logDevice(IMMDevice* argDevice) {
            std::string id;
            LPWSTR      rawId = nullptr;
            if (SUCCEEDED(argDevice->GetId(&rawId))) {
                id = toUtf8(rawId);
                CoTaskMemFree(rawId);
            }
            std::string           name;
            ComPtr<IPropertyStore> properties;
            if (SUCCEEDED(argDevice->OpenPropertyStore(STGM_READ, &properties))) {
                PROPVARIANT value;
                PropVariantInit(&value);
                if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR) {
                    name = toUtf8(value.pwszVal);
                }
                PropVariantClear(&value);
            }
            spdlog::info("microphone_device role=default_capture_console name=\"{}\" id={}", name.empty() ? "unknown" : name, id.empty() ? "unknown" : id);
        }

        // The reason a WASAPI call failed, in words the player can act on.
        std::string describe(HRESULT argResult) {
            if (argResult == E_ACCESSDENIED) {
                return "Windows blocks microphone access (Settings > Privacy > Microphone).";
            }
            if (argResult == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) || argResult == AUDCLNT_E_DEVICE_INVALIDATED) {
                return "No microphone is connected.";
            }
            if (argResult == AUDCLNT_E_DEVICE_IN_USE) {
                return "Another program is using the microphone.";
            }
            return "The microphone could not be opened.";
        }
    }

    MicrophoneTake Microphone::record(const std::function<Control()>& argControl, std::chrono::milliseconds argMaxLength) {
        // 1. Open the default recording device in shared mode, converted by Windows to 16 kHz mono 16-bit.
        // 2. Every POLL_INTERVAL copy the captured packets, then ask argControl whether to go on.
        // 3. End at FINISH, DISCARD, a device error or argMaxLength. The buffer is reserved once, so a
        //    take never grows beyond argMaxLength.
        MicrophoneTake take;
        const auto     fail = [&take](const char* argStep, HRESULT argResult) {
            spdlog::warn("microphone_failed step={} hresult={:08X}", argStep, static_cast<std::uint32_t>(argResult));
            take.error = describe(argResult);
            return take;
        };

        ComScope com;
        if (!com.usable()) {
            return fail("com", E_FAIL);
        }
        ComPtr<IMMDeviceEnumerator> devices;
        HRESULT                     result = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices));
        if (FAILED(result)) {
            return fail("device_enumerator", result);
        }
        ComPtr<IMMDevice> device;
        result = devices->GetDefaultAudioEndpoint(eCapture, eConsole, &device);
        if (FAILED(result)) {
            return fail("default_device", result);
        }
        logDevice(device.Get());
        ComPtr<IAudioClient> client;
        result = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()));
        if (FAILED(result)) {
            return fail("activate", result);
        }

        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = CHANNELS;
        format.nSamplesPerSec = SAMPLE_RATE;
        format.wBitsPerSample = BITS_PER_SAMPLE;
        format.nBlockAlign = static_cast<WORD>(CHANNELS * BITS_PER_SAMPLE / 8);
        format.nAvgBytesPerSec = SAMPLE_RATE * format.nBlockAlign;
        // REFERENCE_TIME counts 100-nanosecond units.
        const auto bufferDuration = static_cast<REFERENCE_TIME>(std::chrono::duration_cast<std::chrono::nanoseconds>(DEVICE_BUFFER).count() / 100);
        result = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, bufferDuration, 0,
            &format, nullptr);
        if (FAILED(result)) {
            return fail("initialize", result);
        }
        ComPtr<IAudioCaptureClient> capture;
        result = client->GetService(IID_PPV_ARGS(&capture));
        if (FAILED(result)) {
            return fail("capture_service", result);
        }
        result = client->Start();
        if (FAILED(result)) {
            return fail("start", result);
        }
        StopOnExit stopOnExit(client.Get());
        // Marks the moment real capture begins (the device was logged above), so a test cue can wait for it.
        spdlog::info("microphone_capture_started");

        const auto  maxBytes = static_cast<std::size_t>(argMaxLength.count()) * SAMPLE_RATE / 1000 * format.nBlockAlign;
        std::string samples;
        samples.reserve(maxBytes);
        bool finished = false;
        while (!finished) {
            std::this_thread::sleep_for(POLL_INTERVAL);
            UINT32 packetFrames = 0;
            while (SUCCEEDED(result = capture->GetNextPacketSize(&packetFrames)) && packetFrames > 0) {
                BYTE*  data = nullptr;
                UINT32 frames = 0;
                DWORD  flags = 0;
                result = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(result)) {
                    break;
                }
                const auto bytes = (std::min)(static_cast<std::size_t>(frames) * format.nBlockAlign, maxBytes - samples.size());
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) {
                    samples.append(bytes, '\0');
                } else {
                    samples.append(reinterpret_cast<const char*>(data), bytes);
                }
                capture->ReleaseBuffer(frames);
                if (samples.size() >= maxBytes) {
                    take.reachedLimit = true;
                    break;
                }
            }
            if (FAILED(result)) {
                return fail("capture", result);
            }
            if (take.reachedLimit) {
                break;
            }
            const auto control = argControl();
            if (control == Control::DISCARD) {
                take.discarded = true;
                return take;
            }
            finished = control == Control::FINISH;
        }

        take.seconds = static_cast<double>(samples.size()) / format.nAvgBytesPerSec;
        if (take.reachedLimit) {
            return take;
        }
        for (std::size_t offset = 0; offset + 1 < samples.size(); offset += 2) {
            std::int16_t sample = 0;
            std::memcpy(&sample, samples.data() + offset, sizeof(sample));
            take.peak = (std::max)(take.peak, sample == INT16_MIN ? 32767 : std::abs(static_cast<int>(sample)));
        }
        take.wav = wavFile(samples);
        return take;
    }

    std::string Microphone::wavFile(const std::string& argSamples) {
        // The canonical 44-byte layout (RIFF, a 16-byte PCM fmt chunk, one data chunk), which is
        // exactly what the server's speech route accepts. All fields are little-endian.
        std::string file;
        file.reserve(WAV_HEADER_BYTES + argSamples.size());
        const auto append = [&file](std::uint32_t argValue, int argBytes) {
            for (int index = 0; index < argBytes; ++index) {
                file.push_back(static_cast<char>((argValue >> (8 * index)) & 0xFF));
            }
        };
        const auto dataBytes = static_cast<std::uint32_t>(argSamples.size());
        const auto blockAlign = static_cast<std::uint32_t>(CHANNELS * BITS_PER_SAMPLE / 8);
        file += "RIFF";
        append(static_cast<std::uint32_t>(WAV_HEADER_BYTES - 8) + dataBytes, 4);
        file += "WAVEfmt ";
        append(16, 4);
        append(1, 2);
        append(CHANNELS, 2);
        append(SAMPLE_RATE, 4);
        append(SAMPLE_RATE * blockAlign, 4);
        append(blockAlign, 2);
        append(BITS_PER_SAMPLE, 2);
        file += "data";
        append(dataBytes, 4);
        file += argSamples;
        return file;
    }
}
