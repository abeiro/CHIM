// Shared access to the optional Phantasm renderer. See Phantasm.h.
#include "skyrim/Phantasm.h"

#include <Windows.h>
#include <atomic>
#include <cstddef>
#include <mutex>

namespace chim {
    namespace {
        namespace ph = PHANTASM_API;

        std::atomic<Phantasm::ViewEvents> viewEvents{nullptr};

        // Game thread (Phantasm delivers there). Stills answer through their own callback, so only views reach here.
        void receiveEvent(const ph::Event* argEvent, void*) {
            const auto receiver = viewEvents.load();
            if (argEvent && receiver) {
                receiver(*argEvent);
            }
        }
    }

    const ph::Interface1* Phantasm::api() {
        // The module handle is read each time: the table lives as long as the process once Phantasm is loaded.
        const auto module = GetModuleHandleW(L"Phantasm.dll");
        const auto getApi = module ? reinterpret_cast<ph::RequestPluginAPIFn>(GetProcAddress(module, "RequestPluginAPI")) : nullptr;
        auto* api = getApi ? static_cast<const ph::Interface1*>(getApi(ph::kInterface1)) : nullptr;
        if (!api || api->size < offsetof(ph::Interface1, pluginVersion) + sizeof(api->pluginVersion) ||
            api->interfaceVersion != ph::kInterface1 || !api->RegisterClient) {
            return nullptr;
        }
        return api;
    }

    ph::ClientId Phantasm::client() {
        // One registration per name per process, so a refusal is remembered rather than retried on every call.
        static std::mutex mutex;
        static ph::ClientId id = 0;
        static bool tried = false;
        std::lock_guard lock(mutex);
        if (!tried) {
            const auto* renderer = api();
            if (!renderer) {
                return 0;
            }
            tried = true;
            if (renderer->RegisterClient("chim", receiveEvent, nullptr, &id) != ph::Result::Ok) {
                id = 0;
                spdlog::warn("phantasm_client_refused");
            }
        }
        return id;
    }

    void Phantasm::setViewEvents(ViewEvents argReceiver) {
        viewEvents.store(argReceiver);
    }
}
