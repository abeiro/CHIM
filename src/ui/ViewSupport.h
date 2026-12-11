// Helpers shared by the PrismaUI views (ChatView, UtilitiesView): moving work to the game thread and
// listening for the key that opens a view.

#pragma once

#include "skyrim/GameTask.h"
#include "ui/UiHost.h"

#include <cstdint>
#include <functional>
#include <utility>

namespace chim {
    // Small helpers with no PrismaUI dependency, so each view keeps its own PrismaUI code.
    class ViewSupport {
    public:
        // A CHIM handoff must not take input from a game menu, even while CHIM itself pauses the game.
        static bool isGameMenuBlocking() {
            auto* ui = RE::UI::GetSingleton();
            return !ui || ui->IsItemMenuOpen() || ui->IsMenuOpen(RE::Console::MENU_NAME) ||
                ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) ||
                ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME);
        }

        // Runs argWork on the game thread; the UI host calls back on its own thread. Inside a Magelight page
        // callback the work goes through Magelight, as SKSE's queue must not be used there.
        static void onGameThread(std::function<void()> argWork) {
            if (UiHost::postFromPageCallback(argWork)) {
                return;
            }
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                GameTask::add(tasks, std::move(argWork));
            }
        }

        // Calls argOnKeyDown with the DirectInput code of every keyboard key pressed. The game keeps a
        // pointer to the listener and the plugin is never unloaded, so it lives for the whole process.
        static void listenForKeys(std::function<void(std::uint32_t)> argOnKeyDown) {
            if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
                input->AddEventSink<RE::InputEvent*>(new KeySink(std::move(argOnKeyDown)));
            }
        }

    private:
        // Reports key-downs of the keyboard. Called by the game on the main thread for every batch of input events.
        class KeySink : public RE::BSTEventSink<RE::InputEvent*> {
        public:
            explicit KeySink(std::function<void(std::uint32_t)> argOnKeyDown) : onKeyDown(std::move(argOnKeyDown)) {}

            // Passes on each key-down and lets the game handle the events as usual.
            RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* argEvents, RE::BSTEventSource<RE::InputEvent*>*) override {
                for (auto* event = argEvents ? *argEvents : nullptr; event; event = event->next) {
                    const auto* button = event->GetEventType() == RE::INPUT_EVENT_TYPE::kButton ? event->AsButtonEvent() : nullptr;
                    if (button && event->GetDevice() == RE::INPUT_DEVICE::kKeyboard && button->IsDown()) {
                        onKeyDown(button->GetIDCode());
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }

        private:
            std::function<void(std::uint32_t)> onKeyDown;
        };
    };
}
