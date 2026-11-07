// The Utilities window, a PrismaUI web view (Data/PrismaUI/views/CHIM4/utilities.html) separate from
// the chat. A key opens it; it holds maintenance tools that are run now and then rather than during
// play, starting with the voice export. Everything PrismaUI-specific stays in src/ui.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace chim {
    // Single Utilities window. Every public method runs on the game's main thread; PrismaUI callbacks,
    // which arrive on PrismaUI's own thread, are moved to the game thread before they act.
    class UtilitiesView {
    public:
        static constexpr auto VIEW_PATH = "CHIM4/utilities.html";
        // JavaScript functions: web -> native command, native -> web updates.
        static constexpr auto COMMAND_FUNCTION = "chim4UtilitiesCommand";
        static constexpr auto SET_VOICE_EXPORT_FUNCTION = "chim4UtilitiesSetVoiceExport";
        // utilities.js sets window.chim4UtilitiesVersion; the plugin only opens a page with this version.
        static constexpr auto PAGE_VERSION = "1";
        static constexpr auto PAGE_CHECK_SCRIPT = "String(window.chim4UtilitiesVersion)";

        // Called when the player presses a tool's button.
        using ActionHandler = std::function<void()>;

        // What the voice export section shows.
        struct VoiceExportState {
            bool        running = false;
            std::size_t total = 0;
            std::size_t stored = 0;
            std::size_t failed = 0;
            std::size_t missing = 0;
            std::string message;
        };

        // Creates the hidden view and listens to argToggleKey (DirectInput code; 0 disables the key).
        // Called once at kDataLoaded. argOnOpen runs each time the window opens, to refresh what it shows.
        static void init(std::uint32_t argToggleKey, ActionHandler argOnExportVoices, ActionHandler argOnStopVoices, ActionHandler argOnOpen);

        // Game-thread visibility check used by window capture.
        static bool isVisible() { return isOpen; }

        // Shows the voice export progress. Kept by the page while the window is hidden.
        static void setVoiceExport(const VoiceExportState& argState);

    private:
        // Shows and focuses the window, or hides it when it is open.
        static void toggle();
        static void open();
        static void close();

        // A command from the page (game thread): {"action":"export_voices" | "stop_voices" | "close"}.
        static void onCommand(const std::string& argJson);

        static inline void*             prisma = nullptr;
        static inline std::uint64_t     view = 0;
        static inline std::atomic<bool> domReady{false};
        static inline std::atomic<bool> pageCompatible{false};
        static inline std::atomic<bool> pageChecked{false};
        static inline bool              isOpen = false;
        static inline std::uint32_t     toggleKey = 0;
        static inline ActionHandler     onExportVoices;
        static inline ActionHandler     onStopVoices;
        static inline ActionHandler     onOpen;
    };
}
