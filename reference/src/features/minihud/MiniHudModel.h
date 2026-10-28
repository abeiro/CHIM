// The MiniHUD's state without the game: the nearby people copied at one capture, the rules
// that bound, de-duplicate and order them, what the MiniHUD shows for the current game
// state, the JSON the MiniHUD page reads and the check that skips unchanged snapshots. It
// has no CommonLibSSE or game dependency, so it is part of chim_transport and can be
// checked outside Skyrim.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace chim {
    // One nearby person as the engine reported them at capture. Only copied values: the
    // runtime form ID, a display name already cleaned by the caller, the distance to the
    // player in game units and two engine flags. Nothing about CHIM, profiles or AI.
    struct NearbyActor {
        std::uint32_t rid = 0;         // runtime form ID; tells apart people with the same name
        std::string   name;            // empty when the engine has no display name
        float         distance = 0.0f; // game units from the player at capture
        bool          dead = false;    // Actor::IsDead() at capture
        bool          combat = false;  // Actor::IsInCombat() at capture
    };

    // How a capture ended.
    enum class MiniHudCapture {
        NONE,         // nothing captured yet, or the snapshot was cleared
        READY,        // the nearby people were read (the list may be empty)
        UNAVAILABLE   // the game could not be read
    };

    // One capture, kept by the MiniHUD until it is cleared. The two fences name the context
    // revision and load generation it was taken in, so it is never shown in another one.
    struct MiniHudSnapshot {
        MiniHudCapture           state = MiniHudCapture::NONE;
        std::vector<NearbyActor> actors;               // bounded, de-duplicated and ordered by normalize()
        std::size_t              found = 0;            // distinct people found before the display limit
        bool                     scanLimited = false;  // the engine listed more actors than were examined
        std::uint64_t            sequence = 0;         // capture number, shown so the player can tell captures apart
        std::uint64_t            contextRevision = 0;
        std::uint32_t            loadGeneration = 0;
    };

    // Everything the MiniHUD depends on at one moment, gathered on the game thread.
    struct MiniHudInputs {
        bool            enabled = false;       // the player turned the MiniHUD on in the master menu
        bool            available = false;     // the MiniHUD view exists and its page has loaded
        bool            gameReady = false;     // a loaded game and neither the Main Menu nor a loading screen
        bool            blockingMenu = false;
        std::uint64_t   contextRevision = 0;   // the current context revision
        std::uint32_t   loadGeneration = 0;    // the current load generation
        MiniHudSnapshot snapshot;
    };

    // One shown person.
    struct MiniHudEntry {
        std::string   name;
        std::string   ref;         // runtime form ID as eight upper-case hex digits
        std::uint32_t meters = 0;  // distance at capture, rounded
        std::string   state;       // "alive", "dead" or "combat"
    };

    // One MiniHUD snapshot. A hidden snapshot carries no state, list or counts.
    struct MiniHudView {
        std::uint64_t             revision = 0;
        bool                      visible = false;
        std::string               state;  // "ready", "cleared" or "unavailable" while visible; empty while hidden
        std::uint64_t             sequence = 0;
        std::vector<MiniHudEntry> entries;
        std::size_t               found = 0;
        bool                      truncated = false;  // more people were found than are shown
        bool                      scanLimited = false;
    };

    // Normalizes captures and derives, serializes and de-duplicates MiniHUD snapshots.
    // Holds no game state.
    class MiniHudModel {
    public:
        // Most actor handles one capture examines; bounds the engine work and the sort.
        static constexpr std::size_t MAX_SCAN_CANDIDATES = 64;
        // Most people one snapshot shows.
        static constexpr std::size_t MAX_ENTRIES = 10;
        // Longest name kept; the caller cuts names to this, a longer one is dropped as unnamed.
        static constexpr std::size_t MAX_NAME_BYTES = 96;
        // Game units per metre (Skyrim: about 70 units to a metre).
        static constexpr float UNITS_PER_METRE = 70.0f;
        // JavaScript-safe integer bound for revisions and capture numbers.
        static constexpr std::uint64_t MAX_TOKEN = 9007199254740991ULL;

        // Turns the copied candidates of one capture into a READY snapshot: entries without a
        // form ID or with a negative or non-finite distance are dropped, a name over
        // MAX_NAME_BYTES is cleared, a repeated form ID keeps its nearest entry, people are
        // ordered by distance then form ID, and at most MAX_ENTRIES are kept. Bounded: the
        // caller passes at most MAX_SCAN_CANDIDATES; extra candidates are ignored and counted
        // as a limited scan.
        static MiniHudSnapshot normalize(std::vector<NearbyActor> argCandidates, bool argScanLimited);

        // True when the snapshot was taken in exactly this context revision and load generation.
        static bool isCurrent(const MiniHudSnapshot& argSnapshot, std::uint64_t argContextRevision, std::uint32_t argLoadGeneration);

        // What the MiniHUD shows for these inputs, without a revision. Hidden first; a snapshot
        // that was never taken, was cleared or belongs to another context or load is "cleared".
        static MiniHudView derive(const MiniHudInputs& argInputs);

        // Serializes the snapshot as the JSON the page's render function reads.
        static std::string renderJson(const MiniHudView& argView);

        // True when argView differs from the last snapshot sent, without recording it.
        [[nodiscard]] bool changed(const MiniHudView& argView) const;

        // Takes the revision for the next changed snapshot. It is used up even when that
        // snapshot cannot be sent, so the page never sees one revision twice.
        [[nodiscard]] std::uint64_t takeRevision();

        // Records argView, already given its revision, as the last snapshot sent. Called only
        // after the page received it, so a snapshot that could not be sent is sent again.
        void commit(const MiniHudView& argView);

        // Forgets the last snapshot, so the next one is sent even if it looks the same.
        void reset() { memberHasLast = false; }

    private:
        MiniHudView   memberLast;
        bool          memberHasLast = false;
        std::uint64_t memberRevision = 0;
    };
}
