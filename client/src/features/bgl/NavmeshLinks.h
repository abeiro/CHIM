// Reads the edge links of every navmesh (NAVM records, NVNM subrecord) from the plugin files of the load order,
// for the Background Life navmesh graph (BglNavGraph). The game keeps a navmesh's own links only while its cell is
// loaded, and its navigation map (NAVI) lacks many of them, so without these the land splits into thousands of
// islands. The files are read by skqe (github.com/cecell/skyrim-query-engine, GPL-3.0), linked into chim.dll; nothing
// here parses plugin bytes. No game code: every input is plain data the game thread collected.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <vector>

namespace chim {
    // Stateless reader. read() blocks for seconds; call it on a worker thread only.
    class NavmeshLinks {
    public:
        // Where one plugin's records land in the running game: FormID = base | (local FormID & mask).
        struct LoadSlot {
            std::uint32_t base = 0;
            std::uint32_t mask = 0;
        };

        // One plugin of the load order, in load order.
        struct Plugin {
            // The file name as the game lists it, such as Skyrim.esm.
            std::string           name;
            std::filesystem::path path;
        };

        struct Result {
            // Each navmesh's runtime FormID and the runtime FormIDs of the navmeshes its winning record links to.
            std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> links;
            std::size_t pluginsRead = 0;
            std::size_t navmeshRecords = 0;
            // Plugins that could not be opened and records that could not be decoded; they add no links.
            std::size_t pluginsFailed = 0;
            std::size_t recordsFailed = 0;
            // Set when the reading was stopped; the links are then incomplete and must not be used.
            bool        stopped = false;
        };

        // Reads every NAVM record of the plugins in load order. A later plugin's record replaces an earlier one, and a
        // deleted record removes the navmesh's links. argSlots holds each loaded plugin by lower-case name; a link to a
        // plugin that is not loaded is dropped.
        static Result read(const std::vector<Plugin>& argPlugins, const std::unordered_map<std::string, LoadSlot>& argSlots, std::stop_token argStop);

        // A plugin name in lower case, as argSlots is keyed.
        static std::string lowerName(std::string_view argName);
    };
}
