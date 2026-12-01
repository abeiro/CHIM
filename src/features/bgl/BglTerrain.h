// Terrain tiles for the Background Life map, generated in game from the player's own terrain LOD
// textures (textures/terrain/tamriel/tamriel.<level>.<x>.<y>.dds and its _n normal map). CHIM ships
// none of them: each tile is read through the game's resource system, so loose files and archives of
// texture mods show through, then hill-shaded and saved as a JPEG under the CHIM4 views folder, where
// the page loads it. A tile's file name holds a signature of its source textures, so a texture change
// builds it again. Tiles are built lazily, only when the page asks for them.
//
// Levels 4, 8, 16 and 32: a tile covers level x level cells (4096 game units each) and is named after
// its south-west cell, a multiple of the level. Tamriel's LOD covers cells -96 to 95 on both axes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace chim {
    // Static. request, cancel, setSink and the deliveries run on the game thread; hashing, the cache and
    // the encoding run on one worker thread of its own.
    class BglTerrain {
    public:
        static constexpr int MIN_CELL = -96;
        static constexpr int MAX_CELL = 96;
        // Most tiles one request may name.
        static constexpr std::size_t MAX_REQUEST = 64;
        // Texture bytes read from the game per game-thread task; a task always reads at least one tile.
        static constexpr std::size_t READ_BYTES_PER_TASK = 2 * 1024 * 1024;
        // Most tiles waiting for the worker; past it the oldest are dropped and the page is told to ask again.
        static constexpr std::size_t MAX_QUEUE = 256;
        // The cache keeps at most this many tiles and bytes; past either, the least recently used go.
        // About 17 KB a vanilla tile: every level 8 to 32 tile plus about 450 level 4 tiles fit.
        static constexpr std::size_t MAX_CACHE_FILES = 1200;
        static constexpr std::uintmax_t MAX_CACHE_BYTES = 32ull * 1024 * 1024;
        // Where the tiles are saved, under the CHIM4 views folder, and the URL the page loads them by.
        static constexpr auto CACHE_URL = "cache/terrain/";

        struct Tile {
            int         level = 0;
            int         x = 0;
            int         y = 0;
            // The page's URL of the JPEG, or empty when the player's game has no such tile.
            std::string src;
            // Dropped from a full queue before it was built: the page should ask again when it needs it.
            bool        retry = false;
        };
        using Sink = std::function<void(const std::vector<Tile>&)>;

        // Receives every tile that becomes known: at once for one already built or missing, later for
        // one that is built now. The Background Life view passes them to the page when it is open.
        static void setSink(Sink argSink);
        // Whether level and the south-west cells form a valid range of at most MAX_REQUEST tiles.
        static bool validRange(int argLevel, int argX0, int argY0, int argX1, int argY1);
        // Asks for the tiles of one level from (argX0, argY0) to (argX1, argY1), inclusive. Invalid ranges are ignored.
        static void request(int argLevel, int argX0, int argY0, int argX1, int argY1);
        // Stops the reads still waiting, for a page that closed: nothing is read from the game during play.
        // Tiles already handed to the worker finish there and are kept in the cache.
        static void cancel();
    };
}
