// Chat window. See ChatView.h. The PrismaUI SDK header needs <Windows.h> for GetModuleHandle, as
// in the previous CHIM plugin; it is only included here.

#include "ui/ChatView.h"

#include "core/LoadEpoch.h"
#include "core/Text.h"

// The SDK calls GetModuleHandle with a wide string, so this unit uses the Unicode Windows API.
#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>

#include "ui/PrismaUI_API.h"

#include <nlohmann/json.hpp>

namespace chim {
    namespace {
        PRISMA_UI_API::IVPrismaUI1* api(void* argPrisma) {
            return static_cast<PRISMA_UI_API::IVPrismaUI1*>(argPrisma);
        }

        // Runs argWork on the game thread; PrismaUI calls back on its own thread.
        void onGameThread(std::function<void()> argWork) {
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask(std::move(argWork));
            }
        }

        // Toggles the chat on a key-down of the configured keyboard key, outside menus that own input.
        class KeySink : public RE::BSTEventSink<RE::InputEvent*> {
        public:
            explicit KeySink(std::function<void(std::uint32_t)> argOnKeyDown) : onKeyDown(std::move(argOnKeyDown)) {}

            // Called by the game on the main thread for every batch of input events.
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
    }

    void ChatView::init(std::uint32_t argToggleKey, SubmitHandler argOnSubmit, TargetHandler argDescribeTarget, CancelHandler argOnCancel, OpenHandler argOnOpen) {
        // The key sink is registered even without PrismaUI, so the key can say why nothing opens.
        toggleKey = argToggleKey;
        onSubmit = std::move(argOnSubmit);
        describeTarget = std::move(argDescribeTarget);
        onCancel = std::move(argOnCancel);
        onOpen = std::move(argOnOpen);
        if (auto* input = RE::BSInputDeviceManager::GetSingleton(); input && toggleKey != 0) {
            // Process lifetime: the game keeps a pointer to the sink and the plugin is never unloaded.
            input->AddEventSink<RE::InputEvent*>(new KeySink([](std::uint32_t argKey) {
                if (argKey == toggleKey) {
                    toggle();
                }
            }));
        }

        prisma = PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1);
        if (!prisma) {
            spdlog::warn("chat_disabled reason=prisma_missing");
            return;
        }
        view = api(prisma)->CreateView(VIEW_PATH, [](PrismaView) {
            domReady = true;
            // The page must be this plugin's chat.js: an older CHIM chat page (left in another mod or
            // folder) never answers our commands and would keep keyboard focus with no way to close it.
            onGameThread([]() {
                api(prisma)->Invoke(view, PAGE_CHECK_SCRIPT, [](const char* argResult) {
                    // The result may come back as plain text or as a JSON string.
                    const std::string_view result = argResult ? argResult : "";
                    pageCompatible = result == PAGE_VERSION || result == std::string("\"") + PAGE_VERSION + "\"";
                    pageChecked = true;
                    if (!pageCompatible) {
                        spdlog::error("chat_disabled reason=page_version_mismatch expected={} found={}", PAGE_VERSION, argResult ? argResult : "none");
                    }
                });
            });
        });
        if (!view || !api(prisma)->IsValid(view)) {
            spdlog::error("chat_disabled reason=view_create_failed path={}", VIEW_PATH);
            view = 0;
            return;
        }
        api(prisma)->Hide(view);
        api(prisma)->RegisterJSListener(view, COMMAND_FUNCTION, [](const char* argJson) {
            // Copied before leaving PrismaUI's thread; the page's string is not ours to keep. The game
            // being played is noted now, so a command that waits across a load is refused.
            onGameThread([json = Text::from(argJson), originEpoch = LoadEpoch::ready()]() { onCommand(json, originEpoch); });
        });
        spdlog::info("chat_view_created path={} toggle_key={}", VIEW_PATH, toggleKey);
    }

    void ChatView::addLine(const std::string& argSpeaker, const std::string& argText, const char* argKind) {
        // The log keeps lines even while the window is hidden, so they are there when it opens.
        callPage(ADD_LINE_FUNCTION, nlohmann::json{{"speaker", Text::limit(argSpeaker, 128)}, {"text", Text::limit(argText, MAX_LINE_LENGTH)}, {"kind", argKind}}
                                        .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
    }

    void ChatView::setStatus(const std::string& argText) {
        // Like the log, the status is kept while the window is hidden.
        callPage(SET_STATUS_FUNCTION, nlohmann::json{{"text", Text::limit(argText, MAX_LINE_LENGTH)}}.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
    }

    void ChatView::toggle() {
        // Ignored while a game menu is open, so the key does not fight the inventory or the console.
        if (isOpen) {
            close();
            return;
        }
        auto* ui = RE::UI::GetSingleton();
        if (ui && ui->GameIsPaused()) {
            return;
        }
        open();
    }

    void ChatView::open() {
        // Shows who will answer, then takes keyboard focus so typing goes to the page. Once open, the
        // open handler given by GameEvents runs.
        if (!prisma || !view) {
            RE::DebugNotification("CHIM chat needs PrismaUI.", nullptr, false);
            return;
        }
        if (!domReady || !pageChecked) {
            RE::DebugNotification("CHIM chat is still loading.", nullptr, false);
            return;
        }
        if (!pageCompatible) {
            RE::DebugNotification("CHIM chat files are outdated: reinstall PrismaUI/views/CHIM4 from this CHIM version.", nullptr, false);
            return;
        }
        if (api(prisma)->HasAnyActiveFocus()) {
            return;
        }
        // The token tells the page which game its draft belongs to; empty while no game is confirmed.
        // While the confirmed game is only suspended (same epoch, e.g. an ordinary save awaiting its
        // receipt) the token issued earlier is repeated so the draft is kept; sends stay refused in
        // onCommand because readiness is checked there, not here. A real load moves the epoch on, so
        // the old token is never repeated for another game.
        const auto readyEpoch = LoadEpoch::ready();
        if (readyEpoch != 0) {
            issuedEpoch = readyEpoch;
        } else if (issuedEpoch != LoadEpoch::current()) {
            issuedEpoch = 0;
        }
        const auto token = issuedEpoch == 0 ? std::string() : std::to_string(issuedEpoch);
        callPage(SET_TARGET_FUNCTION, nlohmann::json{{"name", describeTarget ? describeTarget() : std::string()}, {"token", token}}
                                          .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
        api(prisma)->Show(view);
        // The game pauses while the chat has focus, like a menu, as the previous CHIM chat did.
        if (!api(prisma)->Focus(view, true, false)) {
            api(prisma)->Hide(view);
            spdlog::warn("chat_open_failed reason=focus_refused");
            return;
        }
        isOpen = true;
        if (onOpen) {
            onOpen();
        }
    }

    void ChatView::close() {
        // Gives keyboard focus back to the game before hiding the page.
        if (prisma && view) {
            api(prisma)->Unfocus(view);
            api(prisma)->Hide(view);
        }
        isOpen = false;
    }

    void ChatView::onCommand(const std::string& argJson, std::uint64_t argOriginEpoch) {
        // Commands are data from the page: malformed ones are logged and ignored. A send or cancel of
        // another game is refused before it can end a push-to-talk take or reply of this one.
        const auto command = nlohmann::json::parse(argJson, nullptr, false);
        if (!command.is_object()) {
            spdlog::warn("chat_command_ignored reason=not_json");
            return;
        }
        const auto readText = [&command](const char* argKey) {
            const auto found = command.find(argKey);
            return found != command.end() && found->is_string() ? found->get<std::string>() : std::string();
        };
        const auto action = readText("action");
        const auto token = LoadEpoch::parseToken(readText("token"));
        const bool sameGame = LoadEpoch::isReady(argOriginEpoch) && token == argOriginEpoch;
        if ((action == "send" || action == "cancel") && !sameGame) {
            spdlog::info("chat_command_refused action={} reason=other_game", action);
            if (action == "send") {
                close();
            }
            return;
        }
        if (action == "close") {
            close();
        } else if (action == "cancel") {
            if (onCancel) {
                onCancel();
            }
        } else if (action == "send") {
            const auto text = readText("text");
            // The window closes once the line is sent, so the player can watch the reply in the game.
            if (!text.empty() && onSubmit) {
                onSubmit(Text::limit(text, MAX_LINE_LENGTH));
            }
            close();
        } else {
            spdlog::warn("chat_command_ignored action={}", action);
        }
    }

    void ChatView::callPage(const char* argFunction, const std::string& argJson) {
        // Before the page is ready its functions do not exist yet; the call is dropped.
        if (prisma && view && domReady) {
            api(prisma)->InteropCall(view, argFunction, argJson.c_str());
        }
    }
}
