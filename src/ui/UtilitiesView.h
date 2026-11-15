// The Utilities window, a PrismaUI web view (Data/PrismaUI/views/CHIM4/utilities.html) separate from
// the chat. A key opens it; it holds maintenance tools that are run now and then rather than during
// play: the voice export and the location export. The page is laid out like the Tools foldout of the
// original CHIM master menu. Everything PrismaUI-specific stays in src/ui.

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
        static constexpr auto SET_LOCATION_EXPORT_FUNCTION = "chim4UtilitiesSetLocationExport";
        // utilities.js sets window.chim4UtilitiesVersion; the plugin only opens a page with this version.
        static constexpr auto PAGE_VERSION = "4";
        static constexpr auto PAGE_CHECK_SCRIPT = "String(window.chim4UtilitiesVersion)";
        static constexpr auto SET_OPENING_FUNCTION = "chim4UtilitiesSetOpening";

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

        // What the location export section shows.
        struct LocationExportState {
            bool        running = false;
            std::size_t total = 0;
            std::size_t sent = 0;
            std::size_t stored = 0;
            std::size_t refused = 0;
            std::string message;
        };

        // Creates the hidden view and listens to argToggleKey (DirectInput code; 0 disables the key).
        // Called once at kDataLoaded. argOnOpen runs each time the window opens, to refresh what it shows.
        static void init(std::uint32_t argToggleKey, ActionHandler argOnExportVoices, ActionHandler argOnStopVoices, ActionHandler argOnOpen);

        // Game-thread visibility check used by window capture.
        static bool isVisible() { return isOpen; }

        // Opens the window in place of the CHIM menu, which gives up its focus first. Returns false,
        // and does nothing, unless the menu owned the keyboard.
        static bool openFromMenu();

        // Shows the voice export progress. Kept by the page while the window is hidden.
        static void setVoiceExport(const VoiceExportState& argState);

        // Sets what the location export buttons do. Call once, right after init().
        static void setLocationActions(ActionHandler argOnExportLocations, ActionHandler argOnStopLocations);

        // Shows the location export progress. Kept by the page while the window is hidden.
        static void setLocationExport(const LocationExportState& argState);

    private:
        // Shows and focuses the window, or hides it when it is open.
        static void toggle();
        static void open();
        static void close();
        // Retires the old opening and checks only the newest reported page, on the game thread.
        static void onDomReady(std::uint64_t argGeneration);

        // A command from the page (game thread): {"action":"export_voices" | "stop_voices" |
        // "export_locations" | "stop_locations" | "close" | "menu"}. "menu" is the title: the window
        // closes and the CHIM menu opens. Navigation and close echo the current opening; exports keep
        // their existing payloads. The callback captures the game and page before queueing work.
        static void onCommand(const std::string& argJson, std::uint64_t argEpoch, std::uint64_t argGeneration);

        static inline void*             prisma = nullptr;
        static inline std::uint64_t     view = 0;
        static inline std::atomic<bool> domReady{false};
        static inline std::atomic<bool> pageCompatible{false};
        static inline std::atomic<bool> pageChecked{false};
        static inline bool              isOpen = false;
        static inline std::atomic<std::uint64_t> latestDomGeneration{0};
        static inline std::uint64_t     domGeneration = 0;
        static inline std::uint64_t     openingSequence = 0;
        static inline std::uint64_t     openEpoch = 0;
        static inline std::uint32_t     toggleKey = 0;
        static inline ActionHandler     onExportVoices;
        static inline ActionHandler     onStopVoices;
        static inline ActionHandler     onExportLocations;
        static inline ActionHandler     onStopLocations;
        static inline ActionHandler     onOpen;
    };
}
