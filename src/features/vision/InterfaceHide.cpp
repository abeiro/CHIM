// Hides Skyrim's interface around one Soulgaze capture; see InterfaceHide.h.
#include "features/vision/InterfaceHide.h"

#include "features/vision/WindowCapture.h"
#include "skyrim/GameTask.h"

#include <chrono>
#include <condition_variable>
#include <format>
#include <memory>
#include <thread>

namespace chim {
    namespace {
        // How long the worker waits for the game thread to hide the interface before capturing anyway.
        constexpr auto HIDE_WAIT = std::chrono::milliseconds(500);
        // Time for a few frames to be drawn and presented without the interface before the capture starts.
        constexpr auto SETTLE_TIME = std::chrono::milliseconds(120);

        // Signals the worker once the hide task has run.
        struct HideSignal {
            std::mutex mutex;
            std::condition_variable_any changed;
            bool done = false;
        };
    }

    std::optional<std::string> InterfaceHide::capture(const SKSE::TaskInterface* argTasks, std::uintptr_t argWindow, std::uint64_t argEpoch,
                                                      std::stop_token argStop, float argFov) {
        if (!argTasks) {
            return captureSkyrimWindow(argWindow, argEpoch, argStop);
        }
        // The restore is queued after the hide on the same queue, so it always runs after it, whether or not
        // the worker saw the hide happen. It is queued on every exit, also when the capture throws.
        struct Restore {
            const SKSE::TaskInterface* tasks;
            ~Restore() {
                try {
                    GameTask::add(tasks, [] { InterfaceHide::restore(); });
                } catch (...) {
                    spdlog::warn("soulgaze_interface_restore_failed");
                }
            }
        };
        auto signal = std::make_shared<HideSignal>();
        GameTask::add(argTasks, [signal, argFov] {
            InterfaceHide::hide(argFov);
            {
                std::lock_guard lock(signal->mutex);
                signal->done = true;
            }
            signal->changed.notify_all();
        });
        const Restore restore{argTasks};
        {
            std::unique_lock lock(signal->mutex);
            if (!signal->changed.wait_for(lock, argStop, HIDE_WAIT, [&signal] { return signal->done; }) && !argStop.stop_requested()) {
                spdlog::info("soulgaze_interface_hide_late");
            }
        }
        // Frames already in flight may still show the interface or the old field of view; wait a few frames,
        // stopping early when cancelled.
        const auto settled = std::chrono::steady_clock::now() + SETTLE_TIME;
        while (!argStop.stop_requested() && std::chrono::steady_clock::now() < settled) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return captureSkyrimWindow(argWindow, argEpoch, argStop);
    }

    void InterfaceHide::hide(float argFov) {
        // Only the first of overlapping captures decides; the interface the player hid with "tm" stays theirs.
        std::lock_guard lock(mutex);
        if (holds++ > 0) {
            return;
        }
        auto* ui = RE::UI::GetSingleton();
        hiddenHere = ui && ui->IsShowingMenus();
        if (hiddenHere) {
            ui->ShowMenus(false);
        }
        // The field of view is only narrowed: a player who already plays at or below it keeps theirs.
        const auto* camera = RE::PlayerCamera::GetSingleton();
        fovChanged = false;
        if (argFov > 0.0f && camera && camera->worldFOV > argFov) {
            previousWorldFov = camera->worldFOV;
            previousFirstPersonFov = camera->firstPersonFOV;
            runConsole(std::format("fov {:.0f}", argFov));
            fovChanged = true;
        }
    }

    void InterfaceHide::restore() {
        // The interface comes back only if this class hid it and the player has not shown it again meanwhile.
        std::lock_guard lock(mutex);
        if (holds == 0 || --holds > 0) {
            return;
        }
        if (fovChanged) {
            fovChanged = false;
            runConsole(std::format("fov {:.2f} {:.2f}", previousWorldFov, previousFirstPersonFov));
        }
        if (!hiddenHere) {
            return;
        }
        hiddenHere = false;
        auto* ui = RE::UI::GetSingleton();
        if (ui && !ui->IsShowingMenus()) {
            ui->ShowMenus(true);
        }
    }

    void InterfaceHide::runConsole(const std::string& argCommand) {
        // The engine's temporary console script, as CheatConsole uses it; it is deleted once the command has run.
        const auto factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::Script>();
        const auto created = factory ? factory->Create() : nullptr;
        auto* script = created ? created->As<RE::Script>() : nullptr;
        if (!script) {
            spdlog::warn("soulgaze_console_failed command={} reason=script_unavailable", argCommand);
            return;
        }
        const std::unique_ptr<RE::Script> owned(script);
        owned->SetCommand(argCommand);
        owned->CompileAndRun(nullptr);
    }
}
