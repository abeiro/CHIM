// Places for the Background Life map, read from the running game: the named map markers and the
// buildings of each city and town. A building is an exterior load door whose other side is an
// interior cell with a named location; it is drawn at the door. Only worldspaces that share Skyrim's
// coordinates are read: Tamriel and the worldspaces inside it that use its map or open onto it at the
// same position (the walled cities). Worldspaces with their own coordinates, such as Blackreach or
// Sovngarde, are left out. The persistent references are walked once per process, the first time the
// page opens; doors that are not persistent are added as their cells attach. Each marker says whether
// the player has discovered it; that is read again for every payload, so a reopened page shows places
// discovered since.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace chim {
    // Static, game thread only, except onReferenceAttached, which may be called from any thread.
    class BglPlaces {
    public:
        // Limits of what is kept and sent; a load order beyond them is cut, never refused.
        static constexpr std::size_t MAX_WORLDS = 64;
        static constexpr std::size_t MAX_MARKERS = 2000;
        static constexpr std::size_t MAX_DOORS = 8000;
        static constexpr std::size_t MAX_TOWNS = 200;
        static constexpr std::size_t MAX_BUILDINGS = 120;
        static constexpr std::size_t MAX_DOORS_PER_BUILDING = 8;
        static constexpr std::size_t MAX_NAME = 96;
        // How far from its marker a town's doors may be, in game units (a cell is 4096).
        static constexpr float TOWN_RADIUS = 4500.0f;
        static constexpr float CAPITAL_RADIUS = 6000.0f;
        // A child worldspace whose door lands in Tamriel within this distance of itself shares Tamriel's coordinates.
        static constexpr float GATE_DISTANCE = 8192.0f;
        // Doors of one name closer than this are one building; farther apart, they are two buildings of that name.
        static constexpr float BUILDING_SPREAD = 3072.0f;

        // Walks the places once per process. Later calls do nothing. Game thread.
        static void update();
        // Whether the walk has run, so townAt answers without walking. Game thread.
        static bool isWalked() { return walked; }
        // The place payload for the page, as JSON text. Walks first when needed, and rebuilds it when a
        // marker was discovered since the last payload. Game thread.
        static const std::string& payload();
        // True for Tamriel and the worldspaces found to share its coordinates. Walks first when needed. Game thread.
        static bool onSkyrimMap(const RE::TESWorldSpace* argWorld);
        // From the cell attach event: a door reference that came into a loaded cell. Any thread; the door
        // is read in a game-thread task, and only after the walk.
        static void onReferenceAttached(RE::TESObjectREFR* argReference);

        // The town whose local map a position belongs to, by the rules the doors are grouped by: the walled
        // city of its worldspace, else the nearest town marker within reach. Only a discovered town with
        // buildings counts, as on the page. Walks and builds first when needed. Game thread.
        struct TownHere {
            std::string name;
            bool        capital = false;
        };
        static std::optional<TownHere> townAt(const RE::TESWorldSpace* argWorld, float argX, float argY);

    private:
        struct Marker {
            std::string   name;
            std::uint16_t type = 0;
            RE::FormID    world = 0;
            float         x = 0.0f;
            float         y = 0.0f;
            // The marker reference, for its discovered flag.
            RE::FormID    reference = 0;
            bool          discovered = false;
        };
        struct Door {
            std::string name;
            RE::FormID  world = 0;
            float       x = 0.0f;
            float       y = 0.0f;
        };
        // Reads the persistent references of every worldspace below Tamriel.
        static void walk();
        // A door of a cell that attached after the walk. Game thread.
        static void addLoadedDoor(RE::FormID argReference);
        // Fills argOut when argReference is an exterior load door into a named interior location.
        static bool readDoor(RE::TESObjectREFR& argReference, RE::FormID argWorld, Door& argOut);
        // Reads each marker's discovered flag again. True when any changed.
        static bool readDiscovered();
        // Groups the doors into towns and builds the payload text.
        static void build();

        static inline bool walked = false;
        static inline bool dirty = true;
        static inline std::atomic<bool> listening{false};
        static inline std::vector<Marker> markers;
        static inline std::vector<Door> doors;
        // Doors already kept, by reference, so a door is never counted twice.
        static inline std::unordered_set<RE::FormID> doorRefs;
        static inline std::unordered_set<RE::FormID> sharedWorlds;
        // The towns of the last build, for townAt.
        struct TownArea {
            std::string name;
            bool        capital = false;
            bool        discovered = false;
            bool        hasBuildings = false;
            RE::FormID  ownWorld = 0;
            RE::FormID  markerWorld = 0;
            float       x = 0.0f;
            float       y = 0.0f;
        };
        static inline std::vector<TownArea> townAreas;
        static inline std::string text = "null";
        // What the walk found, for the log and the page.
        static inline std::size_t persistentDoors = 0;
        static inline std::size_t loadedDoors = 0;
        static inline std::size_t unresolvedDoors = 0;
        static inline double walkMs = 0.0;
    };
}
