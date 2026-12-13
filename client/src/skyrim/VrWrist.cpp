// Passive, controller-relative status. Never start a second runtime or claim input.
#include "skyrim/VrWrist.h"
#include "skyrim/WristFace.h"
#include "audio/AudioManager.h"
#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "features/assistant/AssistantDialogue.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/dialogue/OpenMic.h"
#include "features/dialogue/PushToTalk.h"
#include "features/narrator/NarratorDialogue.h"
#include "net/ServerSocket.h"
#include <openvr.h>

namespace chim {
    namespace {
        using Clock = std::chrono::steady_clock;
        std::atomic_int meter{0};
        vr::IVROverlay* overlay = nullptr;
        vr::IVRSystem* systemApi = nullptr;
        vr::VROverlayHandle_t panel = vr::k_ulOverlayHandleInvalid;
        ULONG_PTR drawing = 0;
        float opacity = 0;
        Clock::time_point nextFrame{}, nextText{};
        WristFace lastFace;

        // Bind only the interfaces already supplied by the running game.
        bool connect() {
            const auto module = GetModuleHandleW(L"openvr_api.dll");
            const auto get = module ? reinterpret_cast<decltype(&vr::VR_GetGenericInterface)>(
                GetProcAddress(module, "VR_GetGenericInterface")) : nullptr;
            if (!get) {
                return false;
            }
            vr::EVRInitError error{};
            systemApi = static_cast<vr::IVRSystem*>(get(vr::IVRSystem_Version, &error));
            if (!systemApi || error != vr::VRInitError_None) {
                return false;
            }
            overlay = static_cast<vr::IVROverlay*>(get(vr::IVROverlay_Version, &error));
            return overlay && error == vr::VRInitError_None;
        }

        // Controller local +Y is the outward normal. Require both gaze and wrist rotation.
        bool glancing(const vr::HmdMatrix34_t& head, const vr::HmdMatrix34_t& hand) {
            float distance = 0, gaze = 0, facing = 0;
            for (int i = 0; i < 3; ++i) {
                const auto d = head.m[i][3] - hand.m[i][3];
                distance += d * d;
                gaze += d * head.m[i][2];
                facing += d * hand.m[i][1];
            }
            const float length = std::sqrt(distance);
            return length > 0.12f && length < 0.95f && gaze > 0.87f * length && facing > 0.45f * length;
        }

        // Read local state only. Resolve the intended conversation partner at most four times a second.
        WristFace snapshot(const LoadSession& session) {
            WristFace face;
            face.online = !ServerSocket::get().clientId().empty();
            face.level = meter.exchange(0);
            const std::string_view mic = OpenMic::get().stateName();
            auto& talk = PushToTalk::get();
            if (!face.online) {
                face.state = "Unavailable";
            } else if (talk.recordingHeld() || mic == "hearing") {
                face.state = "Recording";
            } else if (talk.keyTakeActive() || mic == "transcribing") {
                face.state = "Transcribing";
            } else if (AudioManager::get().playingId()) {
                face.state = "Speaking";
            } else if (NarratorDialogue::hasPendingReply()) {
                face.state = "Thinking";
            } else {
                face.state = mic == "listening" ? "Listening" : mic == "muted" ? "Muted" : mic == "paused" ? "Paused" : "Open mic off";
            }
            if (NarratorDialogue::isTarget(session)) {
                face.listener = "Narrator";
            } else if (AssistantDialogue::isTarget(session)) {
                face.listener = "Assistant";
            } else {
                std::string problem;
                const auto target = DialogueRequests::prepareTarget(problem, false, true, true);
                face.listener = target ? target->listenerName : "No listener";
                if (target && target->otherListeners) {
                    face.listener += std::format(" + {}", target->otherListeners);
                }
            }
            return face;
        }
    }

    void VrWrist::samples(std::string_view argPcm) {
        if (!Config::get().vr || !Config::get().vrWristMode) {
            return;
        }
        int peak = 0;
        for (size_t i = 0; i + 2 <= argPcm.size(); i += 2) {
            std::int16_t sample;
            std::memcpy(&sample, argPcm.data() + i, 2);
            peak = std::max(peak, std::abs(static_cast<int>(sample)));
        }
        meter.store(std::min(24, peak / 600));
    }

    void VrWrist::hide() {
        if (panel != vr::k_ulOverlayHandleInvalid) {
            overlay->HideOverlay(panel);
            overlay->DestroyOverlay(panel);
            panel = vr::k_ulOverlayHandleInvalid;
        }
        if (drawing) {
            Gdiplus::GdiplusShutdown(drawing);
            drawing = 0;
        }
        lastFace = {};
        nextText = {};
        opacity = 0;
        meter.store(0);
    }

    void VrWrist::poll() {
        const auto& config = Config::get();
        const auto now = Clock::now();
        if (!config.vr || !config.vrWristMode || now < nextFrame) {
            return;
        }
        nextFrame = now + std::chrono::milliseconds(30);
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        auto* ui = RE::UI::GetSingleton();
        if (!session || !ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)
            || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || !PushToTalk::gameInForeground()) {
            hide();
            return;
        }
        const auto failed = [&]() {
            hide();
            nextFrame = now + std::chrono::seconds(5);
        };
        if ((!overlay || !systemApi) && !connect()) {
            failed();
            return;
        }
        const bool right = config.vrWristHand == 1 || (!config.vrWristHand && config.vrLeftHanded);
        const auto index = systemApi->GetTrackedDeviceIndexForControllerRole(
            right ? vr::TrackedControllerRole_RightHand : vr::TrackedControllerRole_LeftHand);
        vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount]{};
        systemApi->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0, poses, vr::k_unMaxTrackedDeviceCount);
        const auto& head = poses[vr::k_unTrackedDeviceIndex_Hmd];
        if (index >= std::size(poses) || !poses[index].bDeviceIsConnected || !poses[index].bPoseIsValid || !head.bPoseIsValid) {
            hide();
            return;
        }
        const bool visible = config.vrWristMode == 2 || glancing(head.mDeviceToAbsoluteTracking, poses[index].mDeviceToAbsoluteTracking);
        opacity = std::clamp(opacity + (visible ? 0.2f : -0.2f), 0.0f, 1.0f);
        if (!opacity) {
            hide();
            return;
        }
        if (!drawing) {
            Gdiplus::GdiplusStartupInput init;
            if (Gdiplus::GdiplusStartup(&drawing, &init, nullptr) != Gdiplus::Ok
                || overlay->CreateOverlay("chim.wrist", "CHIM", &panel) != vr::VROverlayError_None
                || overlay->SetOverlayWidthInMeters(panel, 0.145f) != vr::VROverlayError_None) {
                failed();
                return;
            }
        }
        if (now >= nextText) {
            nextText = now + std::chrono::milliseconds(250);
            auto face = snapshot(*session);
            if (face != lastFace) {
                auto pixels = face.draw();
                if (pixels.empty() || overlay->SetOverlayRaw(panel, pixels.data(), WristFace::WIDTH, WristFace::HEIGHT, 4)
                    != vr::VROverlayError_None) {
                    failed();
                    return;
                }
                lastFace = std::move(face);
            }
        }
        // Offset towards the forearm and away from controller-mounted meters.
        const vr::HmdMatrix34_t transform = {{{1, 0, 0, 0}, {0, 0, 1, 0.062f}, {0, -1, 0, 0.13f}}};
        if (overlay->SetOverlayTransformTrackedDeviceRelative(panel, index, &transform) != vr::VROverlayError_None
            || overlay->SetOverlayAlpha(panel, opacity) != vr::VROverlayError_None
            || overlay->ShowOverlay(panel) != vr::VROverlayError_None) {
            failed();
        }
    }
}
