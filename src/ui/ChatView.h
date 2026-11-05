// The chat window, a PrismaUI web view (Data/PrismaUI/views/CHIM4/chat.html). A key opens it;
// the player types a line and presses Enter; the line goes to the submit handler. Lines said by
// the player and NPCs are shown in its log. Everything PrismaUI-specific stays in src/ui.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace chim {
    // Single chat window. Every public method runs on the game's main thread; PrismaUI callbacks,
    // which arrive on PrismaUI's own thread, are moved to the game thread before they act.
    class ChatView {
    public:
        static constexpr auto VIEW_PATH = "CHIM4/chat.html";
        // JavaScript functions: web -> native command, native -> web updates.
        static constexpr auto COMMAND_FUNCTION = "chim4ChatCommand";
        static constexpr auto ADD_LINE_FUNCTION = "chim4ChatAddLine";
        static constexpr auto SET_TARGET_FUNCTION = "chim4ChatSetTarget";
        static constexpr auto SET_STATUS_FUNCTION = "chim4ChatSetStatus";
        static constexpr std::size_t MAX_LINE_LENGTH = 1000;
        // chat.js sets window.chim4ChatVersion; the plugin only opens a page with this version.
        static constexpr auto PAGE_VERSION = "5";
        static constexpr auto PAGE_CHECK_SCRIPT = "String(window.chim4ChatVersion)";

        // Receives the text the player sent.
        using SubmitHandler = std::function<void(const std::string&)>;
        // Returns who will answer, shown when the window opens ("Lydia", or a reason nobody can).
        using TargetHandler = std::function<std::string()>;
        // Called when the player presses Cancel reply.
        using CancelHandler = std::function<void()>;
        // Called each time the window opened, such as to check the server connection.
        using OpenHandler = std::function<void()>;

        // Creates the hidden view and listens to argToggleKey (DirectInput code; 0 disables the key).
        // Called once at kDataLoaded. Without PrismaUI the key only shows a notification.
        static void init(std::uint32_t argToggleKey, SubmitHandler argOnSubmit, TargetHandler argDescribeTarget, CancelHandler argOnCancel, OpenHandler argOnOpen);

        // True while the window is shown and owns the keyboard (game thread).
        static bool isVisible() { return isOpen; }

        // Appends a line to the window's log. argKind is "player", "npc" or "system".
        static void addLine(const std::string& argSpeaker, const std::string& argText, const char* argKind);

        // Shows argText as the status line under the conversation; an empty text hides it.
        static void setStatus(const std::string& argText);

    private:
        // Shows and focuses the window, or hides it when it is open.
        static void toggle();
        static void open();
        static void close();

        // A command from the page (game thread): {"action":"send","text":...,"token":...},
        // {"action":"cancel","token":...} or {"action":"close"}. argOriginEpoch is LoadEpoch::ready()
        // when PrismaUI delivered it; a send or cancel counts only when it and the page's token are
        // both the game still being played.
        static void onCommand(const std::string& argJson, std::uint64_t argOriginEpoch);

        // Calls a page function with a JSON argument, once the page is ready.
        static void callPage(const char* argFunction, const std::string& argJson);

        static inline void*               prisma = nullptr;
        static inline std::uint64_t       view = 0;
        static inline std::atomic<bool>   domReady{false};
        static inline std::atomic<bool>   pageCompatible{false};
        static inline std::atomic<bool>   pageChecked{false};
        static inline bool                isOpen = false;
        // Epoch of the token last given to the page (game thread only); 0 before any. Kept so a draft
        // survives a temporary same-epoch suspension; it never makes a send acceptable.
        static inline std::uint64_t       issuedEpoch = 0;
        static inline std::uint32_t       toggleKey = 0;
        static inline SubmitHandler       onSubmit;
        static inline TargetHandler       describeTarget;
        static inline CancelHandler       onCancel;
        static inline OpenHandler         onOpen;
    };
}
