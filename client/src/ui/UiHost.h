// Picks the web UI host the CHIM views run on: Magelight UI when a recent enough version is installed,
// otherwise PrismaUI. Magelight is reached through a bridge that offers PrismaUI's view interface, so
// every view keeps its PrismaUI calls and page files whichever host draws them.

#pragma once

#include <cstdint>
#include <functional>
#include <string_view>

namespace chim {
    // Shared by every view. request() decides the host once; the other methods are safe from any thread.
    class UiHost {
    public:
        // Returns the host as a PRISMA_UI_API::IVPrismaUI1*, or null when neither host is installed.
        // The first call decides the host for the session; call it at kDataLoaded or later.
        static void* request();

        // Name of the engine menu the host opens while one of its views has the keyboard and mouse.
        static std::string_view focusMenuName();

        // Runs argHandler on the game thread when the host takes argView's focus away by itself, such as
        // Magelight's own close key or a load. PrismaUI never does this, so it never calls the handler.
        static void onFocusLost(std::uint64_t argView, void (*argHandler)());

        // Inside a Magelight page callback, queues argWork for the game thread the way Magelight requires
        // and returns true. Elsewhere returns false and leaves argWork to the caller.
        static bool postFromPageCallback(std::function<void()>& argWork);
    };
}
