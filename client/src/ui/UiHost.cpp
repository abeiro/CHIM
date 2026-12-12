// Host choice and the Magelight bridge. See UiHost.h. Both SDK headers need <Windows.h> with the Unicode
// API, so they are only included in source files.

#include "ui/UiHost.h"

#include "skyrim/GameTask.h"

#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>

#include "ui/MagelightUI_API.h"
#include "ui/PrismaUI_API.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace chim {
    namespace {
        namespace ML = MAGELIGHT_API;

        // Oldest Magelight that has every call the bridge uses (page roots and content hit testing).
        constexpr std::uint32_t MIN_MAGELIGHT_VERSION = 10902;
        constexpr auto MOD_ID = "CHIM4";
        constexpr std::string_view PRISMA_FOCUS_MENU = "PrismaUI_FocusMenu";
        constexpr std::string_view MAGELIGHT_FOCUS_MENU = "MagelightFocus";

        // SKSEVR holds its queue lock while a game task can be waiting on PrismaUI. The UI thread
        // must be free to answer that call, even when it has another callback ready to post.
        class VrViewPosts {
        public:
            // One outstanding post covers the whole batch. Never wait for SKSE under this mutex.
            void enqueue(std::function<void()> argWork) {
                std::lock_guard lock(mutex);
                if (pending.size() >= MAX_PENDING) {
                    spdlog::warn("vr_view_post_refused reason=queue_full");
                    return;
                }
                pending.push_back(std::move(argWork));
                if (pending.size() == 1 && !TrySubmitThreadpoolCallback(post, this, nullptr)) {
                    pending.clear();
                    spdlog::error("vr_view_post_refused reason=worker_unavailable");
                }
            }

        private:
            // Only the Windows worker may block adding the task. All game and view access stays
            // inside SKSE's normal dispatch, with the original order and no lock held by CHIM.
            static void CALLBACK post(PTP_CALLBACK_INSTANCE, void* argContext) {
                auto* queue = static_cast<VrViewPosts*>(argContext);
                const auto* tasks = SKSE::GetTaskInterface();
                if (!tasks) {
                    std::lock_guard lock(queue->mutex);
                    queue->pending.clear();
                    spdlog::error("vr_view_post_refused reason=tasks_unavailable");
                    return;
                }
                GameTask::add(tasks, [queue]() {
                    std::vector<std::function<void()>> batch;
                    {
                        std::lock_guard lock(queue->mutex);
                        batch.swap(queue->pending);
                    }
                    for (const auto& work : batch) {
                        work();
                    }
                });
            }

            static constexpr std::size_t MAX_PENDING = 256;
            std::mutex mutex;
            std::vector<std::function<void()>> pending;
        };

        // True while Magelight runs one of the bridge's page callbacks on this thread.
        thread_local bool inPageCallback = false;

        // Marks the current thread as running a page callback for the lifetime of the object.
        class PageCallbackScope {
        public:
            PageCallbackScope() : outer(inPageCallback) {
                inPageCallback = true;
            }
            ~PageCallbackScope() {
                inPageCallback = outer;
            }
            PageCallbackScope(const PageCallbackScope&) = delete;
            PageCallbackScope& operator=(const PageCallbackScope&) = delete;

        private:
            bool outer;
        };

        // Returns argPath as UTF-8, the encoding Magelight takes every path in.
        std::string toUtf8(const std::filesystem::path& argPath) {
            const auto text = argPath.u8string();
            return std::string(reinterpret_cast<const char*>(text.data()), text.size());
        }

        // Offers PrismaUI's view interface on top of Magelight, so the views need no second code path.
        // Every view is fullscreen in the Panel layer, as PrismaUI views are; the PrismaUI page folder is
        // used as is. Focus maps to Magelight's UI mode, which only one view holds at a time.
        class MagelightBridge : public PRISMA_UI_API::IVPrismaUI1 {
        public:
            // Registers CHIM with Magelight. False when Magelight refuses it; PrismaUI is then used instead.
            bool start(const ML::MagelightApi4* argApi) {
                api = argApi;
                ML::ModDesc desc{};
                desc.size = sizeof(desc);
                desc.modId = MOD_ID;
                desc.displayName = "CHIM";
                desc.minHostVersion = MIN_MAGELIGHT_VERSION;
                desc.callbackThread = ML::CallbackThread::GameThread;
                desc.onEvent = &MagelightBridge::onEvent;
                desc.user = this;
                if (const auto result = api->RegisterMod(&desc, &mod); result != ML::Result::Ok) {
                    spdlog::warn("magelight_register_failed result={} reason={}", static_cast<int>(result), lastError());
                    return false;
                }
                // The browser window frames the CHIM server's pages and the map loads its tiles, as on
                // PrismaUI. The server need not run on this machine, so any address is allowed.
                api->SetNetworkPolicy(mod, ML::NetworkPolicy::Any);
                wchar_t exe[MAX_PATH]{};
                GetModuleFileNameW(nullptr, exe, MAX_PATH);
                viewsFolder = std::filesystem::path(exe).parent_path() / L"Data" / L"PrismaUI" / L"views";
                // Pages read only their own folder unless told otherwise; the CHIM pages share theme and images.
                std::error_code error;
                if (const auto pages = viewsFolder / L"CHIM4"; std::filesystem::is_directory(pages, error) &&
                    api->AddPageRoot(mod, toUtf8(pages).c_str()) != ML::Result::Ok) {
                    spdlog::warn("magelight_page_root_failed reason={}", lastError());
                }
                current = this;
                otherHost = static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1));
                return true;
            }

            // Records what to run when Magelight ends argView's focus by itself.
            void setFocusLostHandler(PrismaView argView, void (*argHandler)()) {
                std::lock_guard lock(mutex);
                views[argView].onFocusLost = argHandler;
            }

            // Queues argWork for the game thread through Magelight, which is safe inside its callbacks.
            bool post(std::function<void()>& argWork) {
                auto box = std::make_unique<std::function<void()>>(std::move(argWork));
                const auto run = [](void* argUser) {
                    const std::unique_ptr<std::function<void()>> work(static_cast<std::function<void()>*>(argUser));
                    GameTask::run(*work);
                };
                if (api->PostGameTask(run, box.get()) != ML::Result::Ok) {
                    argWork = std::move(*box);
                    return false;
                }
                box.release();
                return true;
            }

            PrismaView CreateView(const char* argHtmlPath, PRISMA_UI_API::OnDomReadyCallback argOnDomReady) noexcept override {
                // Shown at creation like a PrismaUI view; every CHIM view hides itself right after.
                const auto path = toUtf8(viewsFolder / std::filesystem::path(argHtmlPath ? argHtmlPath : ""));
                const auto name = std::string(argHtmlPath ? argHtmlPath : "") + "#" + std::to_string(++createdViews);
                ML::ViewDesc desc{};
                desc.size = sizeof(desc);
                desc.name = name.c_str();
                desc.htmlPath = path.c_str();
                desc.fullscreen = true;
                desc.startVisible = true;
                desc.layer = ML::Layer::Panel;
                desc.onDomReady = &MagelightBridge::onDomReady;
                ML::ViewId view = 0;
                if (const auto result = api->CreateViewEx(mod, &desc, &view); result != ML::Result::Ok) {
                    spdlog::error("magelight_view_create_failed path={} result={} reason={}", path, static_cast<int>(result), lastError());
                    return 0;
                }
                {
                    std::lock_guard lock(mutex);
                    views[view].onDomReady = argOnDomReady;
                }
                // The pages handle Escape themselves (closing a dialog before the window), as on PrismaUI.
                api->SetEscapeCapture(view, true);
                setPointerThrough(view, true);
                return view;
            }

            void Invoke(PrismaView argView, const char* argScript, PRISMA_UI_API::JSCallback argCallback) noexcept override {
                // EvalJS answers on the game thread, like an event; PrismaUI answered on its own thread.
                if (!argCallback) {
                    api->InvokeJS(argView, argScript);
                    return;
                }
                api->EvalJS(argView, argScript, &MagelightBridge::onScriptResult, reinterpret_cast<void*>(argCallback));
            }

            void InteropCall(PrismaView argView, const char* argFunctionName, const char* argArgument) noexcept override {
                // Same name and behaviour on both hosts: calls window.<name>(argument).
                api->InteropCall(argView, argFunctionName, argArgument);
            }

            void RegisterJSListener(PrismaView argView, const char* argFunctionName, PRISMA_UI_API::JSListenerCallback argCallback) noexcept override {
                // Installs the same window.<name>(argument) global the page already calls.
                api->RegisterJSListenerEx(argView, argFunctionName, &MagelightBridge::onPageCall, reinterpret_cast<void*>(argCallback));
            }

            bool HasFocus(PrismaView argView) noexcept override {
                // Counts a request Magelight has not entered yet, as PrismaUI reports focus at once.
                return argView != 0 && focused.load() == argView;
            }

            bool Focus(PrismaView argView, bool argPauseGame, bool) noexcept override {
                // Magelight always manages its own focus menu, so there is nothing to disable. The view is
                // raised first so it takes the pointer above any other CHIM view that is shown. Reclaim keeps
                // the mode when another CHIM window released it a moment ago and has not been processed yet.
                if (!api->IsViewValid(argView)) {
                    return false;
                }
                api->RaiseView(argView);
                const auto flags = (argPauseGame ? ML::kUIModeFlagPause : ML::kUIModeFlagNone) | ML::kUIModeFlagReclaim;
                if (const auto result = api->RequestUIMode(argView, flags); result != ML::Result::Ok) {
                    spdlog::warn("magelight_focus_refused view={} result={} reason={}", argView, static_cast<int>(result), lastError());
                    return false;
                }
                focused = argView;
                setPointerThrough(argView, false);
                return true;
            }

            void Unfocus(PrismaView argView) noexcept override {
                // An entry Magelight has not run yet is withdrawn; one that has run is released.
                auto expected = argView;
                if (argView == 0 || !focused.compare_exchange_strong(expected, 0)) {
                    return;
                }
                setPointerThrough(argView, true);
                api->CancelUIModeRequest(mod);
                api->ReleaseUIMode(mod);
            }

            void Show(PrismaView argView) noexcept override {
                // Visibility is tracked here because Magelight has no query for it.
                api->ShowView(argView, true);
                setHidden(argView, false);
            }

            void Hide(PrismaView argView) noexcept override {
                // A hidden Magelight page pauses its animations until it is shown again.
                api->ShowView(argView, false);
                setHidden(argView, true);
            }

            bool IsHidden(PrismaView argView) noexcept override {
                // Unknown views count as hidden.
                std::lock_guard lock(mutex);
                const auto found = views.find(argView);
                return found == views.end() || found->second.hidden;
            }

            int GetScrollingPixelSize(PrismaView argView) noexcept override {
                // Magelight cannot be asked, so the last value set here is returned.
                std::lock_guard lock(mutex);
                const auto found = views.find(argView);
                return found == views.end() ? DEFAULT_SCROLL_STEP : found->second.scrollStep;
            }

            void SetScrollingPixelSize(PrismaView argView, int argPixelSize) noexcept override {
                // Pixels per mouse wheel notch.
                api->SetScrollStep(argView, argPixelSize);
                std::lock_guard lock(mutex);
                views[argView].scrollStep = argPixelSize;
            }

            bool IsValid(PrismaView argView) noexcept override {
                // True while the view exists.
                return argView != 0 && api->IsViewValid(argView);
            }

            void Destroy(PrismaView argView) noexcept override {
                // Magelight refuses to destroy the view holding UI mode, so it gives the focus back first.
                Unfocus(argView);
                api->DestroyView(argView);
                std::lock_guard lock(mutex);
                views.erase(argView);
            }

            void SetOrder(PrismaView argView, int argOrder) noexcept override {
                // Magelight orders views within their layer from 0 up; PrismaUI's negative order means lowest.
                api->SetViewOrder(argView, static_cast<std::uint64_t>((std::max)(argOrder, 0)));
            }

            int GetOrder(PrismaView argView) noexcept override {
                // 0 when Magelight cannot answer.
                std::uint64_t order = 0;
                api->GetViewOrder(argView, &order);
                return static_cast<int>(order);
            }

            void CreateInspectorView(PrismaView) noexcept override {
                // Magelight creates its inspector when it is first shown.
            }

            void SetInspectorVisibility(PrismaView argView, bool argVisible) noexcept override {
                // Shows or hides Magelight's page inspector.
                api->ShowInspector(argView, argVisible);
            }

            bool IsInspectorVisible(PrismaView argView) noexcept override {
                // False when Magelight cannot answer.
                bool visible = false;
                api->IsInspectorVisible(argView, &visible);
                return visible;
            }

            void SetInspectorBounds(PrismaView, float, float, unsigned int, unsigned int) noexcept override {
                // Magelight places its inspector itself.
            }

            bool HasAnyActiveFocus() noexcept override {
                // Neither host sees the other's focus, so PrismaUI is asked too when it is also installed.
                return focused.load() != 0 || api->IsUIModeActive() || (otherHost && otherHost->HasAnyActiveFocus());
            }

            // The bridge in use, set once start() succeeded; null while PrismaUI (or nothing) is the host.
            static inline std::atomic<MagelightBridge*> current{nullptr};

        private:
            static constexpr int DEFAULT_SCROLL_STEP = 40;

            // What the bridge keeps per view.
            struct ViewState {
                PRISMA_UI_API::OnDomReadyCallback onDomReady = nullptr;
                void (*onFocusLost)() = nullptr;
                bool hidden = false;
                int scrollStep = DEFAULT_SCROLL_STEP;
            };

            // Text of Magelight's last failure for CHIM, for the log.
            std::string lastError() const {
                const auto* text = api && mod ? api->GetLastErrorMessage(mod) : nullptr;
                return text ? text : "";
            }

            void setHidden(PrismaView argView, bool argHidden) {
                // Called by Show and Hide only.
                std::lock_guard lock(mutex);
                views[argView].hidden = argHidden;
            }

            void setPointerThrough(PrismaView argView, bool argThrough) {
                // A shown CHIM page without focus (the closed chat, the info HUD) lets the pointer reach any
                // window beneath its empty parts, so it never covers another mod's window. With the focus it
                // takes the whole screen, as on PrismaUI.
                if (api->QueryCapability("hitTest") == 1) {
                    api->SetViewHitTest(argView, argThrough ? ML::kHitTestContent : ML::kHitTestRect);
                }
            }

            // Page loaded (Magelight's page thread). Calls the view's PrismaUI callback there, as PrismaUI did.
            // Magelight's DOM ready carries no user pointer, so the one bridge is found through current.
            static void onDomReady(ML::ViewId argView) {
                auto* self = current.load();
                if (!self) {
                    return;
                }
                PRISMA_UI_API::OnDomReadyCallback callback = nullptr;
                {
                    std::lock_guard lock(self->mutex);
                    if (const auto found = self->views.find(argView); found != self->views.end()) {
                        callback = found->second.onDomReady;
                    }
                }
                if (callback) {
                    const PageCallbackScope scope;
                    callback(argView);
                }
            }

            // A page called a registered window function (Magelight's page thread).
            static void onPageCall(ML::ViewId, const char* argArgument, void* argUser) {
                const PageCallbackScope scope;
                reinterpret_cast<PRISMA_UI_API::JSListenerCallback>(argUser)(argArgument ? argArgument : "");
            }

            // An Invoke script finished (game thread). A script error is logged and reported as its text.
            static void onScriptResult(ML::ViewId argView, const char* argResult, const char* argException, void* argUser) {
                if (argException && *argException) {
                    spdlog::warn("magelight_script_failed view={} error={}", argView, argException);
                }
                reinterpret_cast<PRISMA_UI_API::JSCallback>(argUser)(argResult ? argResult : "");
            }

            // Magelight events (game thread). A focus CHIM did not give up itself ended, so the view is told.
            static void onEvent(const ML::EventData* argEvent, void* argUser) {
                auto* self = static_cast<MagelightBridge*>(argUser);
                if (!argEvent || !self) {
                    return;
                }
                if (argEvent->type == ML::Event::UIModeEntered && self->focused.load() == 0) {
                    // An entry that ran after CHIM already closed its window: give the mode straight back.
                    self->api->ReleaseUIMode(self->mod);
                    return;
                }
                if (argEvent->type != ML::Event::UIModeExited && argEvent->type != ML::Event::UIModeRefused) {
                    return;
                }
                auto lost = argEvent->view ? argEvent->view : self->focused.load();
                if (lost == 0 || !self->focused.compare_exchange_strong(lost, 0)) {
                    return;
                }
                self->setPointerThrough(lost, true);
                void (*handler)() = nullptr;
                {
                    std::lock_guard lock(self->mutex);
                    if (const auto found = self->views.find(lost); found != self->views.end()) {
                        handler = found->second.onFocusLost;
                    }
                }
                spdlog::info("magelight_focus_lost view={} event={} detail={}", lost, static_cast<int>(argEvent->type),
                    argEvent->detail ? argEvent->detail : "");
                if (handler) {
                    GameTask::run(handler);
                }
            }

            const ML::MagelightApi4*        api = nullptr;
            ML::ModId                       mod = 0;
            std::filesystem::path           viewsFolder;
            PRISMA_UI_API::IVPrismaUI1*     otherHost = nullptr;
            std::atomic<PrismaView>         focused{0};
            std::uint32_t                   createdViews = 0;
            std::mutex                      mutex;
            std::unordered_map<PrismaView, ViewState> views;

        };
    }

    void* UiHost::request() {
        // Decided once. A Magelight too old for the bridge, or one that refuses CHIM, leaves PrismaUI.
        static void* const host = []() -> void* {
            if (const auto* api = ML::RequestApi4()) {
                if (api->hostVersionNumber < MIN_MAGELIGHT_VERSION) {
                    spdlog::warn("ui_host_skipped host=magelight version={} needs=1.9.2", api->hostVersion ? api->hostVersion : "?");
                } else {
                    static MagelightBridge bridge;
                    if (bridge.start(api)) {
                        spdlog::info("ui_host host=magelight version={}", api->hostVersion ? api->hostVersion : "?");
                        return static_cast<PRISMA_UI_API::IVPrismaUI1*>(&bridge);
                    }
                }
            }
            void* prisma = PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1);
            spdlog::info("ui_host host={}", prisma ? "prismaui" : "none");
            return prisma;
        }();
        return host;
    }

    std::string_view UiHost::focusMenuName() {
        // Each host opens its own engine menu while a view has the focus.
        return MagelightBridge::current.load() ? MAGELIGHT_FOCUS_MENU : PRISMA_FOCUS_MENU;
    }

    void UiHost::onFocusLost(std::uint64_t argView, void (*argHandler)()) {
        // Only Magelight takes the focus away by itself.
        if (auto* bridge = MagelightBridge::current.load(); bridge && argView != 0) {
            bridge->setFocusLostHandler(argView, argHandler);
        }
    }

    void UiHost::postFromPageCallback(std::function<void()> argWork) {
        // Magelight forbids SKSE's AddTask inside its callbacks (it can hang Skyrim VR).
        auto* bridge = MagelightBridge::current.load();
        if (bridge && inPageCallback && bridge->post(argWork)) {
            return;
        }
        if (!REL::Module::IsVR()) {
            GameTask::add(SKSE::GetTaskInterface(), std::move(argWork));
            return;
        }
        // Like the registered page callbacks, the queue must survive until process exit.
        static auto* const posts = new VrViewPosts();
        posts->enqueue(std::move(argWork));
    }
}
