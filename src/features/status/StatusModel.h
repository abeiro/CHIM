// The status bar's state without the game: the chat activity the chat panel reports, the
// rules that turn it and the game state into what the status bar shows, the JSON the
// status page reads and the check that skips unchanged snapshots. It has no CommonLibSSE
// or game dependency, so it is part of chim_transport and can be checked outside Skyrim.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace chim {
    // What the chat panel's own state says about its open session, copied under its lock.
    // Nothing here is guessed: every field mirrors one existing chat panel field. The two
    // fences name the context revision and load generation the session was opened in, so
    // a copy kept from an earlier context is never shown as the current chat.
    struct ChatActivity {
        bool          open = false;          // a chat panel session is open
        std::string   status;                // the panel status: idle, sending, cancelling, cancelled or error
        bool          accepted = false;      // the server accepted the live turn
        bool          voicePending = false;  // the shown reply waits for its local playback
        bool          speaking = false;      // playback of that reply was observed (voiceStarted)
        std::string   target;                // the name of the person the panel was opened for
        std::uint64_t contextRevision = 0;   // the context revision the session was opened in
        std::uint32_t loadGeneration = 0;    // the load generation the session was opened in
    };

    // Everything the status bar depends on at one moment, gathered on the game thread.
    struct StatusInputs {
        bool          enabled = false;       // the player turned the status bar on in the master menu
        bool          available = false;     // the status view exists and its page has loaded
        bool          gameReady = false;     // a loaded game and neither the Main Menu nor a loading screen
        bool          blockingMenu = false;
        bool          connected = false;     // the context is ready and has a server connection
        std::uint64_t contextRevision = 0;   // the current context revision
        std::uint32_t loadGeneration = 0;    // the current load generation
        ChatActivity  chat;
    };

    // One status snapshot. A hidden snapshot carries no connection, activity or target.
    struct StatusView {
        std::uint64_t revision = 0;
        bool          visible = false;
        std::string   connection;  // "online" or "offline" while visible, empty while hidden
        std::string   activity;    // none, ready, sending, waiting, voice, speaking, cancelling, cancelled or error
        std::string   target;      // empty without an open chat
    };

    // Derives, serializes and de-duplicates status snapshots. Holds no game state.
    class StatusModel {
    public:
        // Longest target name the page is sent; the page cuts it shorter for display.
        static constexpr std::size_t MAX_TARGET_BYTES = 96;
        // JavaScript-safe integer bound for revisions.
        static constexpr std::uint64_t MAX_TOKEN = 9007199254740991ULL;

        // What the status bar shows for these inputs, without a revision. Hidden first,
        // then the chat activity of the open session in priority order (see the .cpp).
        // A session from another context revision or load generation, or any session
        // while disconnected, shows no person and no activity.
        static StatusView derive(const StatusInputs& argInputs);

        // Serializes the snapshot as the JSON the page's render function reads.
        static std::string renderJson(const StatusView& argView);

        // Keeps the last snapshot sent. Returns true and gives argView the next revision
        // when it differs from that snapshot; an unchanged snapshot is not sent again.
        bool accept(StatusView& argView);

        // True when argView differs from the last snapshot sent, without recording it.
        [[nodiscard]] bool changed(const StatusView& argView) const;

        // Takes the revision for the next changed snapshot. It is used up even when that
        // snapshot cannot be sent, so the page never sees one revision twice.
        [[nodiscard]] std::uint64_t takeRevision();

        // Records argView, already given its revision by takeRevision(), as the last
        // snapshot sent. Called only after the page received it, so a snapshot that
        // could not be sent is never skipped as unchanged.
        void commit(const StatusView& argView);

        // Forgets the last snapshot, so the next one is sent even if it looks the same
        // (used when the page has just loaded).
        void reset() { memberHasLast = false; }

    private:
        StatusView    memberLast;
        bool          memberHasLast = false;
        std::uint64_t memberRevision = 0;
    };

    // Which blocking menus are open, kept from their open and close events in the order
    // the game reports them. Overlapping menus are tracked separately, so the set stays
    // non-empty until the last of them closed. Each menu is one bit, so the set is bounded.
    class BlockingMenuSet {
    public:
        // Number of distinct menus the set can track.
        static constexpr std::size_t CAPACITY = 64;

        // Marks the menu at argIndex open or closed. Returns false for an index outside the
        // set; repeated events for one menu change nothing.
        bool update(std::size_t argIndex, bool argOpening) noexcept;

        // True while at least one tracked menu is open.
        [[nodiscard]] bool any() const noexcept { return memberOpen != 0; }

    private:
        std::uint64_t memberOpen = 0;
    };
}
