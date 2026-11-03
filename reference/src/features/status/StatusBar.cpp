// The PrismaUI status bar (see StatusBar.h): its view, the player's switch and the
// event-driven, de-duplicated status snapshots.

#include "features/status/StatusBar.h"

#include "skyrim/SkseTasks.h"

// PrismaUI_API.h is the unmodified PrismaUI modder SDK header; it resolves
// PrismaUI.dll with GetModuleHandle(L"..."), so the wide-character variant is
// selected for that header only (this target is not built with UNICODE).
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <Windows.h>
#undef GetModuleHandle
#define GetModuleHandle GetModuleHandleW
#include "PrismaUI_API.h"
#undef GetModuleHandle

#include <string>
#include <type_traits>
#include <utility>

namespace chim {
    namespace {
        constexpr auto STATUS_VIEW_PATH = "CHIM4/status.html";
        constexpr auto STATUS_RENDER_FUNCTION = "chim4StatusRender";

        // onChatActivity() relies on this to stay free of allocation and exceptions.
        static_assert(std::is_nothrow_move_assignable_v<ChatActivity>);
        // Every blocking menu needs its own entry in the set.
        static_assert(GameState::BLOCKING_MENU_COUNT <= BlockingMenuSet::CAPACITY);
    }

    StatusBar* StatusBar::memberInstance = nullptr;

    // Called once at plugin load, before the view and its DOM-ready callback exist.
    StatusBar::StatusBar(GameState& argGameState, GameContext& argContext, Log& argLog) :
        memberGameState(argGameState), memberContext(argContext), memberLog(argLog) {
        memberInstance = this;
    }

    // Prisma thread: forwards to the one instance.
    void StatusBar::domReadyCallback(std::uint64_t argView) {
        if (memberInstance) {
            memberInstance->onDomReady(argView);
        }
    }

    // Game thread. The inputs are read now, so a render queued earlier always shows the
    // current state. The page is sent the snapshot before the view is shown, and the
    // cleared hidden snapshot before it is hidden, so it never shows a stale person.
    // The snapshot is recorded as sent only after every call succeeded; any failure goes
    // to recoverRenderFailure(). Focus is never requested: the view only displays.
    void StatusBar::render() noexcept {
        if (!memberPrisma || !memberView || !memberDomReady) {
            return;
        }
        try {
            StatusInputs inputs;
            inputs.enabled = memberEnabled;
            inputs.available = true;
            inputs.gameReady = memberGameState.contextReady();
            // The menu events decide; the engine check only adds menus that opened before
            // the status bar heard of them, or a missing UI. It can only hide the bar.
            inputs.blockingMenu = memberBlockingMenus.any() || GameState::blockingMenuOpen();
            const auto context = memberContext.snapshot();
            inputs.connected = context.ready && !context.clientId.empty();
            inputs.contextRevision = context.revision;
            inputs.loadGeneration = memberGameState.loadGeneration();
            inputs.chat = memberChat;
            auto view = StatusModel::derive(inputs);
            if (!memberModel.changed(view)) {
                return;
            }
            view.revision = memberModel.takeRevision();
            const auto json = StatusModel::renderJson(view);
            if (!memberAppearance.empty()) { memberPrisma->InteropCall(memberView, "chim4AppearanceRender", memberAppearance.c_str()); }
            memberPrisma->InteropCall(memberView, STATUS_RENDER_FUNCTION, json.c_str());
            const bool hidden = memberPrisma->IsHidden(memberView);
            if (view.visible && hidden) {
                memberPrisma->Show(memberView);
            } else if (!view.visible && !hidden) {
                memberPrisma->Hide(memberView);
            }
            memberModel.commit(view);
        } catch (...) {
            recoverRenderFailure(std::current_exception());
        }
    }

    // Game thread. The next render sends a full snapshot again, and until then the bar is
    // hidden when the view still answers, so an old person or activity is not left on
    // screen. A failing Hide() is not reported separately: the failure that led here is.
    void StatusBar::recoverRenderFailure(std::exception_ptr argError) noexcept {
        memberModel.reset();
        memberRenderOwed = true;
        try {
            if (!memberPrisma->IsHidden(memberView)) {
                memberPrisma->Hide(memberView);
            }
        } catch (...) {
            // The owed render retries the snapshot and the visibility together.
        }
        memberLog.writeFailure("status_render_failed", {}, {}, argError);
    }

    // Any thread. At most one render task is queued at a time, so a burst of chat and
    // context changes becomes one snapshot. A render that cannot be queued is owed, which
    // stays one flag however many requests fail.
    void StatusBar::requestRender() noexcept {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberRenderOwed = true;
            SkseTasks::reportEnqueueFailure("status_render");
            return;
        }
        if (memberRenderQueued.exchange(true)) {
            return;
        }
        try {
            tasks->AddTask([this]() {
                memberRenderQueued = false;
                render();
            });
        } catch (...) {
            // A later request may queue again; until then the snapshot is owed.
            memberRenderQueued = false;
            memberRenderOwed = true;
            SkseTasks::reportEnqueueFailure("status_render");
        }
    }

    // Game thread: the switch only changes this process; the snapshot follows at once.
    void StatusBar::setEnabled(bool argEnabled) {
        if (!isAvailable()) {
            return;
        }
        memberEnabled = argEnabled;
        memberLog.write("status_bar_switched", std::string("enabled=") + (argEnabled ? "1" : "0"));
        render();
    }

    // Game thread: the activity is moved in, which allocates nothing and cannot throw.
    void StatusBar::onChatActivity(ChatActivity&& argActivity) noexcept {
        memberChat = std::move(argActivity);
        if (memberEnabled) {
            requestRender();
        }
    }

    // Any thread: the task reads the new context on the game thread.
    void StatusBar::onContextChanged() {
        requestRender();
    }

    // Game thread. The blocking menu is recorded before any render, because the engine may
    // not report an opening menu as open yet and a render queued earlier may run next.
    // Each menu keeps its own entry, so with overlapping menus the bar stays hidden until
    // the close event of the last one.
    void StatusBar::onMenu(std::string_view argMenu, bool argOpening) noexcept {
        const auto index = GameState::blockingMenuIndex(argMenu);
        const bool blocking = index < GameState::BLOCKING_MENU_COUNT;
        if (blocking) {
            memberBlockingMenus.update(index, argOpening);
        }
        if (blocking && argOpening) {
            render();
        } else {
            requestRender();
        }
    }

    // Game thread: the page of this view finished loading. The first snapshot is always sent.
    void StatusBar::domReady(std::uint64_t argView) {
        if (argView != memberView || memberDomReady) {
            return;
        }
        memberDomReady = true;
        memberModel.reset();
        memberLog.write("status_view_ready");
        render();
    }

    // Prisma thread: queues domReady(). If that fails, the view is kept for the
    // recovery step.
    void StatusBar::onDomReady(std::uint64_t argView) {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberDomReadyDeferred = argView;
            SkseTasks::reportEnqueueFailure("status_dom_ready");
            return;
        }
        try {
            tasks->AddTask([this, argView]() { domReady(argView); });
        } catch (...) {
            memberDomReadyDeferred = argView;
            SkseTasks::reportEnqueueFailure("status_dom_ready");
        }
    }

    // Game thread, at DataLoaded. No listener is registered: the page sends nothing.
    void StatusBar::init() {
        memberPrisma = static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1));
        if (!memberPrisma) {
            memberLog.write("status_bar_disabled", "reason=prisma_missing");
            return;
        }
        memberView = memberPrisma->CreateView(STATUS_VIEW_PATH, domReadyCallback);
        if (!memberView || !memberPrisma->IsValid(memberView)) {
            memberView = 0;
            memberLog.write("status_bar_disabled", "reason=view_create_failed");
            return;
        }
        memberPrisma->Hide(memberView);
        memberLog.write("status_view_created");
    }

    // Game thread: the DOM-ready keeps its own check and marks only the current view.
    void StatusBar::applyDeferredDomReady() {
        if (const auto view = memberDomReadyDeferred.exchange(0); view != 0) {
            domReady(view);
        }
    }

    // Game thread: the render reads the current state; a failing one is owed again.
    void StatusBar::applyDeferredRender() noexcept {
        if (memberRenderOwed.exchange(false)) {
            render();
        }
    }
}
