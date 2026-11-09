// Utilities window. See UtilitiesView.h. Built like ChatView: the PrismaUI SDK header needs
// <Windows.h> with the Unicode API, so it is only included here.

#include "ui/UtilitiesView.h"

#include "core/Text.h"
#include "ui/ViewSupport.h"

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
    }

    void UtilitiesView::init(std::uint32_t argToggleKey, ActionHandler argOnExportVoices, ActionHandler argOnStopVoices, ActionHandler argOnOpen) {
        // The key is listened to even without PrismaUI, so pressing it can say why nothing opens.
        toggleKey = argToggleKey;
        onExportVoices = std::move(argOnExportVoices);
        onStopVoices = std::move(argOnStopVoices);
        onOpen = std::move(argOnOpen);
        if (toggleKey != 0) {
            ViewSupport::listenForKeys([](std::uint32_t argKey) {
                if (argKey == toggleKey) {
                    toggle();
                }
            });
        }

        prisma = PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1);
        if (!prisma) {
            spdlog::warn("utilities_disabled reason=prisma_missing");
            return;
        }
        view = api(prisma)->CreateView(VIEW_PATH, [](PrismaView) {
            domReady = true;
            // As for the chat, a page from another CHIM version is never focused: it could not be closed.
            ViewSupport::onGameThread([]() {
                api(prisma)->Invoke(view, PAGE_CHECK_SCRIPT, [](const char* argResult) {
                    const std::string_view result = argResult ? argResult : "";
                    pageCompatible = result == PAGE_VERSION || result == std::string("\"") + PAGE_VERSION + "\"";
                    pageChecked = true;
                    if (!pageCompatible) {
                        spdlog::error("utilities_disabled reason=page_version_mismatch expected={} found={}", PAGE_VERSION, argResult ? argResult : "none");
                    }
                });
            });
        });
        if (!view || !api(prisma)->IsValid(view)) {
            spdlog::error("utilities_disabled reason=view_create_failed path={}", VIEW_PATH);
            view = 0;
            return;
        }
        api(prisma)->Hide(view);
        api(prisma)->RegisterJSListener(view, COMMAND_FUNCTION, [](const char* argJson) {
            // Copied before leaving PrismaUI's thread; the page's string is not ours to keep.
            ViewSupport::onGameThread([json = Text::from(argJson)]() { onCommand(json); });
        });
        spdlog::info("utilities_view_created path={} toggle_key={}", VIEW_PATH, toggleKey);
    }

    void UtilitiesView::setVoiceExport(const VoiceExportState& argState) {
        // Before the page is ready its functions do not exist yet; the window asks again when it opens.
        if (!prisma || !view || !domReady) {
            return;
        }
        const auto json = nlohmann::json{{"running", argState.running},
            {"total", argState.total},
            {"stored", argState.stored},
            {"failed", argState.failed},
            {"missing", argState.missing},
            {"message", Text::limit(argState.message, 1000)}}
                              .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        api(prisma)->InteropCall(view, SET_VOICE_EXPORT_FUNCTION, json.c_str());
    }

    void UtilitiesView::setLocationActions(ActionHandler argOnExportLocations, ActionHandler argOnStopLocations) {
        // Kept apart from init() so each tool wires its own buttons.
        onExportLocations = std::move(argOnExportLocations);
        onStopLocations = std::move(argOnStopLocations);
    }

    void UtilitiesView::setLocationExport(const LocationExportState& argState) {
        // Same rule as the voice export: nothing is sent before the page is ready.
        if (!prisma || !view || !domReady) {
            return;
        }
        const auto json = nlohmann::json{{"running", argState.running},
            {"total", argState.total},
            {"sent", argState.sent},
            {"stored", argState.stored},
            {"refused", argState.refused},
            {"message", Text::limit(argState.message, 1000)}}
                              .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        api(prisma)->InteropCall(view, SET_LOCATION_EXPORT_FUNCTION, json.c_str());
    }

    void UtilitiesView::toggle() {
        // Ignored while a game menu is open, like the chat key.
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

    void UtilitiesView::open() {
        // Shows the window with mouse focus; the game pauses while it is open, as with the chat.
        if (!prisma || !view) {
            RE::DebugNotification("CHIM utilities need PrismaUI.", nullptr, false);
            return;
        }
        if (!domReady || !pageChecked) {
            RE::DebugNotification("CHIM utilities are still loading.", nullptr, false);
            return;
        }
        if (!pageCompatible) {
            RE::DebugNotification("CHIM utilities files are outdated: reinstall PrismaUI/views/CHIM4 from this CHIM version.", nullptr, false);
            return;
        }
        if (api(prisma)->HasAnyActiveFocus()) {
            return;
        }
        api(prisma)->Show(view);
        if (!api(prisma)->Focus(view, true, false)) {
            api(prisma)->Hide(view);
            spdlog::warn("utilities_open_failed reason=focus_refused");
            return;
        }
        isOpen = true;
        if (onOpen) {
            onOpen();
        }
    }

    void UtilitiesView::close() {
        // Gives keyboard focus back to the game before hiding the page. A running export goes on.
        if (prisma && view) {
            api(prisma)->Unfocus(view);
            api(prisma)->Hide(view);
        }
        isOpen = false;
    }

    void UtilitiesView::onCommand(const std::string& argJson) {
        // Commands are data from the page: malformed ones are logged and ignored.
        const auto command = nlohmann::json::parse(argJson, nullptr, false);
        const auto found = command.is_object() ? command.find("action") : command.end();
        const auto action = command.is_object() && found != command.end() && found->is_string() ? found->get<std::string>() : std::string();
        if (action == "close") {
            close();
        } else if (action == "export_voices") {
            if (onExportVoices) {
                onExportVoices();
            }
        } else if (action == "stop_voices") {
            if (onStopVoices) {
                onStopVoices();
            }
        } else if (action == "export_locations") {
            if (onExportLocations) {
                onExportLocations();
            }
        } else if (action == "stop_locations") {
            if (onStopLocations) {
                onStopLocations();
            }
        } else {
            spdlog::warn("utilities_command_ignored action={}", action);
        }
    }
}
