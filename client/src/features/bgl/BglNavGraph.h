// The navmesh graph of the player's load order, for real Background Life travel times. The server finds walking
// routes on it (POST /api/v1/bgl/nav-graph, then BglRoutes), so the hours an NPC's trip takes follow the roads and
// passes instead of a straight line over the mountains.
//
// Nodes are the navmeshes of the game's navigation map (NAVI), copied on the game thread at kDataLoaded: each one's
// approximate centre and the worldspace or interior cell it is in. Edges are the navigation map's own links, the edge
// links of every navmesh record in the plugin files (NavmeshLinks, read on a worker thread), and doors: a navmesh with a
// door is joined to the navmesh of the door it leads to. The file links are cached in the SKSE log folder, keyed by the
// load order and each plugin's size and time, so a later start with the same plugins skips the reading.
//
// Once a compatible server is connected the graph's signature is checked, and the graph uploaded when the server does
// not have it. Any failure leaves the server without a graph for this load order, and travel keeps the straight
// distance. Design notes: docs/design/bgl-nav-graph.md.
#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace chim {
    // Single shared service. start() runs on the game thread; onServerReady() from any thread; everything else on the
    // service's own worker thread.
    class BglNavGraph {
    public:
        static constexpr auto UPLOAD_PATH = "/api/v1/bgl/nav-graph";
        // The edge links cache, in the SKSE log folder.
        static constexpr auto CACHE_FILE = "chim_navmesh_links.bin";
        static constexpr std::uint32_t CACHE_VERSION = 1;
        // Largest graph sent: the server refuses more (BglRoutes::MAX_NODES, MAX_EDGES, MAX_FRAMES).
        static constexpr std::size_t MAX_NODES = 100000;
        static constexpr std::size_t MAX_EDGES = 400000;
        static constexpr std::size_t MAX_FRAMES = 20000;
        // Tamriel in Skyrim.esm, whose largest connected part is logged.
        static constexpr std::uint32_t TAMRIEL = 0x0000003C;

        // Returns the shared service.
        static BglNavGraph& get();

        // Game thread, kDataLoaded: copies the navigation map and the door links, lists the load order and starts the
        // worker, which reads or loads the file links and builds the graph. A second call does nothing.
        void start();

        // Any thread: a compatible server answered the handshake. The worker checks the graph's signature with it, and
        // uploads the graph when the server does not have it, once the graph is built.
        void onServerReady();

    private:
        BglNavGraph() = default;

        // One navmesh as the game thread copied it.
        struct Navmesh {
            std::uint32_t              id = 0;
            // The worldspace outdoors, the cell indoors.
            std::uint32_t              frame = 0;
            bool                       interior = false;
            float                      x = 0.0f;
            float                      y = 0.0f;
            float                      z = 0.0f;
            // Navmeshes the navigation map links it to, and those its doors lead to.
            std::vector<std::uint32_t> links;
        };

        struct Input {
            std::vector<Navmesh>                       navmeshes;
            std::vector<std::string>                   pluginNames;
            std::vector<std::filesystem::path>         pluginPaths;
            // Loaded plugins by lower-case name: base and mask of their runtime FormIDs.
            std::unordered_map<std::string, std::pair<std::uint32_t, std::uint32_t>> slots;
            std::optional<std::filesystem::path>       cacheFile;
            std::size_t                                doorLinks = 0;
        };

        // The worker: builds the graph, then uploads it each time a server becomes ready.
        void run(std::stop_token argStop, Input argInput);

        // Returns the file links of the load order from the cache, or reads them and saves the cache; empty on failure.
        std::optional<std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>> fileLinks(const Input& argInput, std::stop_token argStop);

        // Builds the upload body and its signature from the navmeshes and all their links; false when the graph is
        // empty or past the server's limits.
        bool build(const Input& argInput, const std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>& argFileLinks);

        // Checks the signature with the server and uploads the graph when it is missing; true when the server has it.
        bool upload(std::stop_token argStop);

        std::mutex                  mutex;
        std::condition_variable_any wake;
        bool                        started = false;
        // Raised by each onServerReady(); the worker uploads once for each new value.
        std::uint64_t               serverReady = 0;
        std::jthread                worker;

        // Worker thread only.
        std::string signature;
        std::string body;
    };
}
