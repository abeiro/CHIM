// The Background Life navmesh graph: read from the plugin files on a worker thread and uploaded to the server. See
// BglNavGraph.h.
#include "features/bgl/BglNavGraph.h"
#include "core/Config.h"
#include "features/bgl/NavmeshLinks.h"
#include "net/ApiClient.h"
#include "skyrim/PluginForms.h"

#include <nlohmann/json.hpp>

#include <Windows.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <format>
#include <numeric>
#include <system_error>
#include <unordered_set>
#include <utility>

namespace chim {
    namespace {
        using Clock = std::chrono::steady_clock;

        double millisecondsSince(Clock::time_point argStart) {
            return std::chrono::duration<double, std::milli>(Clock::now() - argStart).count();
        }

        // FNV-1a, 64 bits: the graph signature. Not a security hash; it only tells versions apart.
        std::uint64_t fnv(std::string_view argText, std::uint64_t argHash = 0xcbf29ce484222325ull) {
            for (const unsigned char character : argText) {
                argHash = (argHash ^ character) * 0x100000001b3ull;
            }
            return argHash;
        }

        // Appends an integer to the body without the cost of a stream.
        void appendNumber(std::string& argOut, long long argValue) {
            char       buffer[24];
            const auto end = std::to_chars(buffer, buffer + sizeof(buffer), argValue).ptr;
            argOut.append(buffer, end);
        }

        // The root of argNode's connected part, halving paths on the way.
        std::size_t rootOf(std::vector<std::size_t>& argParents, std::size_t argNode) {
            while (argParents[argNode] != argNode) {
                argParents[argNode] = argParents[argParents[argNode]];
                argNode = argParents[argNode];
            }
            return argNode;
        }
    }

    BglNavGraph& BglNavGraph::get() {
        // Heap allocated and never deleted, like the other shared services: its worker may still run at exit.
        static auto* instance = new BglNavGraph();
        return *instance;
    }

    void BglNavGraph::start() {
        // Only the load order is read here, on the game thread; the files are read and the graph built on the worker.
        // The game's own navigation map (TES::navMeshInfoMap) is not used: it is built on first use and empty here.
        {
            std::lock_guard lock(mutex);
            if (started) {
                return;
            }
            started = true;
        }
        if (!Config::get().bglNavGraph) {
            spdlog::info("bgl_nav_graph_off reason=config");
            return;
        }
        const auto began = Clock::now();
        auto*      data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            spdlog::warn("bgl_nav_graph_unavailable reason=no_data_handler");
            return;
        }
        Input input;

        // The load order, with where each plugin's records land in the running game.
        std::error_code error;
        const auto      dataFolder = std::filesystem::current_path(error) / "Data";
        for (auto* file : data->files) {
            if (!file || error) {
                continue;
            }
            const std::string name(file->GetFilename());
            const auto        probe = PluginForms::formId(*data, 0xFFF, name);
            if (probe == 0) {
                continue;
            }
            const bool light = (probe >> 24) == 0xFE;
            input.slots[NavmeshLinks::lowerName(name)] = light ? std::pair{probe & 0xFFFFF000u, 0xFFFu} : std::pair{probe & 0xFF000000u, 0xFFFFFFu};
            input.pluginNames.push_back(name);
            input.pluginPaths.push_back(dataFolder / name);
        }
        if (const auto logDirectory = SKSE::log::log_directory()) {
            input.cacheFile = *logDirectory / CACHE_FILE;
        }
        spdlog::info("bgl_nav_graph_start plugins={} ms={:.1f}", input.pluginNames.size(), millisecondsSince(began));
        worker = std::jthread([this, input = std::move(input)](std::stop_token argStop) mutable { run(argStop, std::move(input)); });
    }

    void BglNavGraph::onServerReady() {
        // The worker uploads for each new value; a value raised before the graph is built is handled once it is.
        {
            std::lock_guard lock(mutex);
            serverReady++;
        }
        wake.notify_all();
    }

    void BglNavGraph::run(std::stop_token argStop, Input argInput) {
        // Build once, then check and upload for each server that becomes ready. Reading the plugins can take minutes, so
        // the thread gives way to every thread of the game.
        if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST)) {
            spdlog::warn("bgl_nav_graph_priority_failed code={}", GetLastError());
        }
        const auto began = Clock::now();
        const auto graph = navmeshes(argInput, argStop);
        if (!graph || argStop.stop_requested() || !build(argInput, *graph)) {
            return;
        }
        spdlog::info("bgl_nav_graph_ready signature={} bytes={} ms={:.0f}", signature, body.size(), millisecondsSince(began));
        std::uint64_t handled = 0;
        while (!argStop.stop_requested()) {
            std::uint64_t target = 0;
            {
                std::unique_lock lock(mutex);
                if (!wake.wait(lock, argStop, [&] { return serverReady != handled; })) {
                    return;
                }
                target = serverReady;
            }
            upload(argStop);
            handled = target;
        }
    }

    std::optional<BglNavGraph::Navmeshes> BglNavGraph::navmeshes(const Input& argInput, std::stop_token argStop) {
        // Every plugin that changed since the cache was saved is read again; the rest come from the cache.
        const auto began = Clock::now();
        std::vector<NavmeshLinks::Plugin>                         plugins;
        std::unordered_map<std::string, NavmeshLinks::LoadSlot> slots;
        for (std::size_t index = 0; index < argInput.pluginNames.size(); ++index) {
            plugins.push_back({argInput.pluginNames[index], argInput.pluginPaths[index]});
        }
        for (const auto& [name, slot] : argInput.slots) {
            slots[name] = {slot.first, slot.second};
        }
        const auto result = NavmeshLinks::read(plugins, slots, argInput.cacheFile.value_or(std::filesystem::path{}), argStop);
        if (result.stopped) {
            return std::nullopt;
        }

        // Each navmesh of the navigation map with its NAVI and NAVM links, then the navmeshes its doors lead to: a door
        // joins its navmesh to the navmeshes of the door it leads to.
        Navmeshes graph;
        graph.list.reserve(result.navigation.size());
        std::unordered_map<std::uint32_t, std::vector<std::size_t>> navmeshesOfDoor;
        for (const auto& [id, info] : result.navigation) {
            Navmesh navmesh{id, info.frame, info.interior, info.x, info.y, info.z, info.links};
            if (const auto found = result.links.find(id); found != result.links.end()) {
                navmesh.links.insert(navmesh.links.end(), found->second.begin(), found->second.end());
            }
            for (const auto door : info.doors) {
                navmeshesOfDoor[door].push_back(graph.list.size());
            }
            graph.list.push_back(std::move(navmesh));
        }
        for (const auto& [door, indexes] : navmeshesOfDoor) {
            const auto teleport = result.teleports.find(door);
            const auto found = teleport != result.teleports.end() ? navmeshesOfDoor.find(teleport->second) : navmeshesOfDoor.end();
            if (found == navmeshesOfDoor.end()) {
                continue;
            }
            for (const auto index : indexes) {
                for (const auto other : found->second) {
                    graph.list[index].links.push_back(graph.list[other].id);
                    graph.doorLinks++;
                }
            }
        }
        spdlog::info("bgl_nav_links_read plugins={} cached_plugins={} failed_plugins={} navmeshes={} navmesh_records={} failed_records={} load_doors={} door_links={} ms={:.0f}",
            result.pluginsRead, result.pluginsCached, result.pluginsFailed, graph.list.size(), result.navmeshRecords, result.recordsFailed, result.teleports.size(), graph.doorLinks,
            millisecondsSince(began));
        return graph;
    }

    bool BglNavGraph::build(const Input& argInput, const Navmeshes& argNavmeshes) {
        // Nodes in FormID order and edges as sorted pairs, so the same load order always gives the same signature.
        std::vector<const Navmesh*> navmeshes;
        for (const auto& navmesh : argNavmeshes.list) {
            navmeshes.push_back(&navmesh);
        }
        std::sort(navmeshes.begin(), navmeshes.end(), [](const Navmesh* argA, const Navmesh* argB) { return argA->id < argB->id; });
        std::unordered_map<std::uint32_t, std::uint32_t> indexOf;
        for (std::uint32_t index = 0; index < navmeshes.size(); ++index) {
            indexOf.emplace(navmeshes[index]->id, index);
        }
        std::vector<std::pair<std::uint32_t, bool>>                 frames;
        std::unordered_map<std::uint64_t, std::uint32_t>            frameIndex;
        std::vector<std::uint32_t>                                  frameOfNode;
        std::vector<std::pair<std::uint32_t, std::uint32_t>>        edges;
        for (std::uint32_t index = 0; index < navmeshes.size(); ++index) {
            const auto& navmesh = *navmeshes[index];
            const auto  frameKey = (static_cast<std::uint64_t>(navmesh.interior) << 32) | navmesh.frame;
            const auto [frame, added] = frameIndex.emplace(frameKey, static_cast<std::uint32_t>(frames.size()));
            if (added) {
                frames.emplace_back(navmesh.frame, navmesh.interior);
            }
            frameOfNode.push_back(frame->second);
            for (const auto target : navmesh.links) {
                const auto other = indexOf.find(target);
                if (other != indexOf.end() && other->second != index) {
                    edges.emplace_back(std::min(index, other->second), std::max(index, other->second));
                }
            }
        }
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        if (navmeshes.empty() || navmeshes.size() > MAX_NODES || edges.size() > MAX_EDGES || frames.size() > MAX_FRAMES) {
            spdlog::warn("bgl_nav_graph_refused nodes={} edges={} frames={}", navmeshes.size(), edges.size(), frames.size());
            return false;
        }

        // Connected parts, for the log: Tamriel should be one large part.
        std::vector<std::size_t> parents(navmeshes.size());
        std::iota(parents.begin(), parents.end(), std::size_t{0});
        for (const auto& [a, b] : edges) {
            parents[rootOf(parents, a)] = rootOf(parents, b);
        }
        std::unordered_map<std::size_t, std::size_t> sizes;
        std::unordered_map<std::size_t, std::size_t> tamrielSizes;
        for (std::size_t node = 0; node < navmeshes.size(); ++node) {
            const auto root = rootOf(parents, node);
            sizes[root]++;
            if (!navmeshes[node]->interior && navmeshes[node]->frame == TAMRIEL) {
                tamrielSizes[root]++;
            }
        }
        const auto largest = [](const std::unordered_map<std::size_t, std::size_t>& argSizes) {
            std::size_t best = 0;
            for (const auto& [root, size] : argSizes) {
                best = std::max(best, size);
            }
            return best;
        };

        // The upload body: the signature covers everything after it.
        std::string payload = "\"plugins\":[";
        for (std::size_t index = 0; index < argInput.pluginNames.size(); ++index) {
            payload += (index ? "," : "") + nlohmann::json(argInput.pluginNames[index]).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        }
        payload += "],\"frames\":[";
        for (std::size_t index = 0; index < frames.size(); ++index) {
            payload += std::format("{}{{\"rid\":\"{:08X}\",\"interior\":{}}}", index ? "," : "", frames[index].first, frames[index].second);
        }
        payload += "],\"nodes\":[";
        for (std::size_t index = 0; index < navmeshes.size(); ++index) {
            const auto& navmesh = *navmeshes[index];
            if (index) {
                payload += ',';
            }
            appendNumber(payload, frameOfNode[index]);
            for (const float coordinate : {navmesh.x, navmesh.y, navmesh.z}) {
                payload += ',';
                appendNumber(payload, std::lround(std::clamp(coordinate, -4194304.0f, 4194304.0f)));
            }
        }
        payload += "],\"edges\":[";
        for (std::size_t index = 0; index < edges.size(); ++index) {
            if (index) {
                payload += ',';
            }
            appendNumber(payload, edges[index].first);
            payload += ',';
            appendNumber(payload, edges[index].second);
        }
        payload += ']';
        signature = std::format("{:016x}", fnv(payload));
        body = std::format("{{\"type\":\"bgl.nav.graph\",\"signature\":\"{}\",", signature) + payload + "}";
        spdlog::info("bgl_nav_graph_built nodes={} frames={} edges={} door_links={} components={} largest={} tamriel_largest={} tamriel_nodes={}",
            navmeshes.size(), frames.size(), edges.size(), argNavmeshes.doorLinks, sizes.size(), largest(sizes), largest(tamrielSizes),
            std::accumulate(tamrielSizes.begin(), tamrielSizes.end(), std::size_t{0}, [](std::size_t argSum, const auto& argEntry) { return argSum + argEntry.second; }));
        return true;
    }

    bool BglNavGraph::upload(std::stop_token argStop) {
        // One check per ready server; the graph goes only when the server answers that it does not have it.
        const auto check = ApiClient::get().postNavGraph(std::format(R"({{"type":"bgl.nav.graph.check","signature":"{}"}})", signature), argStop);
        if (check.status != 200 || !check.body.is_object() || check.body.value("type", "") != "bgl.nav.graph.status") {
            spdlog::info("bgl_nav_graph_check_failed status={} error={}", check.status, check.error);
            return false;
        }
        if (check.body.value("known", false)) {
            spdlog::info("bgl_nav_graph_known signature={}", signature);
            return true;
        }
        const auto began = Clock::now();
        const auto stored = ApiClient::get().postNavGraph(body, argStop);
        if (stored.status != 200 || !stored.body.is_object() || !stored.body.value("known", false)) {
            spdlog::warn("bgl_nav_graph_upload_failed status={} bytes={} error={}", stored.status, body.size(),
                stored.body.is_object() ? stored.body.value("error", stored.error) : stored.error);
            return false;
        }
        spdlog::info("bgl_nav_graph_uploaded signature={} bytes={} nodes={} edges={} ms={:.0f}", signature, body.size(), stored.body.value("nodes", 0),
            stored.body.value("edges", 0), millisecondsSince(began));
        return true;
    }
}
