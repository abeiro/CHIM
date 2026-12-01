// Terrain tiles for the Background Life map. Only the engine reads run on the game thread, a few
// megabytes per task and only while the page is open; hashing, the cache and the encoding run on one
// worker thread, and each outcome returns to the game thread before it is delivered.
#include "features/bgl/BglTerrain.h"
#include "features/bgl/TerrainTile.h"
#include "ui/ViewSupport.h"

#include <Windows.h>
#include <objbase.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <format>
#include <fstream>
#include <mutex>
#include <system_error>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace chim {
    namespace {
        enum class State : std::uint8_t { Unknown, Reading, Building, Ready, Missing };

        struct Entry {
            State       state = State::Unknown;
            std::string src;
        };

        struct Job {
            int                       level = 0;
            int                       x = 0;
            int                       y = 0;
            std::vector<std::uint8_t> colour;
            std::vector<std::uint8_t> normal;
        };

        // Game thread only.
        std::unordered_map<std::uint64_t, Entry> entries;
        std::deque<std::tuple<int, int, int>>    toRead;
        // Changes on cancel, so a read task queued before it does nothing.
        std::uint64_t                            readGeneration = 0;
        bool                                     readScheduled = false;
        BglTerrain::Sink                         sink;
        std::size_t                              readCount = 0;
        std::size_t                              readBytes = 0;
        double                                   readMs = 0.0;

        // Set once on the game thread before the worker starts; read-only afterwards.
        std::filesystem::path cachePath;
        bool                  cacheReady = false;

        // Shared with the worker.
        std::mutex              queueMutex;
        std::condition_variable queueSignal;
        std::deque<Job>         jobs;
        bool                    workerStarted = false;

        // Worker thread only: the batch since the queue was last empty.
        std::size_t batchTiles = 0;
        std::size_t batchCached = 0;
        double      batchMs = 0.0;
        double      batchMaxMs = 0.0;
        std::size_t batchBytes = 0;

        std::uint64_t key(int argLevel, int argX, int argY) {
            return (static_cast<std::uint64_t>(static_cast<std::uint8_t>(argLevel)) << 32) |
                   (static_cast<std::uint64_t>(static_cast<std::uint16_t>(argX)) << 16) | static_cast<std::uint16_t>(argY);
        }

        std::string fileName(int argLevel, int argX, int argY, std::uint64_t argSignature) {
            return std::format("{}.{}.{}.{:016x}.jpg", argLevel, argX, argY, argSignature);
        }

        // The cache folder, created on first use. PrismaUI serves the views from Data/PrismaUI/views.
        bool ensureCache() {
            if (cacheReady) {
                return true;
            }
            std::error_code error;
            const auto      path = std::filesystem::current_path(error) / "Data" / "PrismaUI" / "views" / "CHIM4" / "cache" / "terrain";
            if (error) {
                return false;
            }
            std::filesystem::create_directories(path, error);
            if (error) {
                spdlog::warn("bgl_terrain_cache_failed reason=create_directories");
                return false;
            }
            cachePath = path;
            cacheReady = true;
            spdlog::info("bgl_terrain_cache path={} max_files={} max_bytes={}", cachePath.string(), BglTerrain::MAX_CACHE_FILES,
                BglTerrain::MAX_CACHE_BYTES);
            return true;
        }

        void deliver(const std::vector<BglTerrain::Tile>& argTiles) {
            if (sink && !argTiles.empty()) {
                sink(argTiles);
            }
        }

        // The whole file at argPath (relative to Data), through archives and loose files alike.
        bool readFile(const std::string& argPath, std::vector<std::uint8_t>& argOut) {
            RE::BSResourceNiBinaryStream stream(argPath);
            if (!stream.good() || !stream.stream) {
                return false;
            }
            const auto size = stream.stream->totalSize;
            if (size == 0 || size > TerrainTile::MAX_TEXTURE_BYTES) {
                return false;
            }
            argOut.resize(size);
            return stream.read(argOut.data(), size);
        }

        // Worker thread: the tile's JPEG next to the others, written whole before it takes its name;
        // older builds of the same tile are removed. A failed write leaves no partial file.
        bool save(const Job& argJob, const std::vector<std::uint8_t>& argJpeg, const std::string& argName) {
            const auto      target = cachePath / argName;
            const auto      partial = cachePath / (argName + ".part");
            std::error_code error;
            bool            written = false;
            {
                std::ofstream out(partial, std::ios::binary | std::ios::trunc);
                written = out && out.write(reinterpret_cast<const char*>(argJpeg.data()), static_cast<std::streamsize>(argJpeg.size())) && out.flush();
            }
            if (written) {
                std::filesystem::rename(partial, target, error);
            }
            if (!written || error) {
                std::error_code ignored;
                std::filesystem::remove(partial, ignored);
                return false;
            }
            const auto prefix = std::format("{}.{}.{}.", argJob.level, argJob.x, argJob.y);
            for (const auto& file : std::filesystem::directory_iterator(cachePath, error)) {
                const auto name = file.path().filename().string();
                if (name != argName && name.starts_with(prefix) && name.ends_with(".jpg") && name.size() == argName.size()) {
                    std::error_code ignored;
                    std::filesystem::remove(file.path(), ignored);
                }
            }
            return true;
        }

        // The level, x and y a cache file name starts with, or false for a name that is not a tile.
        bool parseName(const std::string& argName, int& argLevel, int& argX, int& argY) {
            unsigned long long signature = 0;
            char               rest = 0;
            return std::sscanf(argName.c_str(), "%d.%d.%d.%16llx.jp%c", &argLevel, &argX, &argY, &signature, &rest) == 5 && rest == 'g';
        }

        // Game thread: tiles evicted from the cache are built again when asked for.
        void forget(const std::vector<std::tuple<int, int, int, std::string>>& argEvicted) {
            for (const auto& [level, x, y, src] : argEvicted) {
                const auto found = entries.find(key(level, x, y));
                if (found != entries.end() && found->second.state == State::Ready && found->second.src == src) {
                    found->second = {};
                }
            }
        }

        // Worker thread: removes leftover partial files, then the least recently used tiles (oldest write
        // time; a cache hit touches its file) until the cache is within MAX_CACHE_FILES and MAX_CACHE_BYTES.
        void trimCache() {
            struct File {
                std::filesystem::path           path;
                std::filesystem::file_time_type time;
                std::uintmax_t                  bytes = 0;
            };
            std::vector<File> files;
            std::uintmax_t    total = 0;
            std::error_code   error;
            for (const auto& file : std::filesystem::directory_iterator(cachePath, error)) {
                std::error_code fileError;
                const auto      extension = file.path().extension();
                if (extension == ".part") {
                    std::filesystem::remove(file.path(), fileError);
                } else if (extension == ".jpg") {
                    File entry{file.path(), file.last_write_time(fileError), file.file_size(fileError)};
                    if (!fileError) {
                        total += entry.bytes;
                        files.push_back(std::move(entry));
                    }
                }
            }
            std::size_t kept = files.size();
            if (kept > BglTerrain::MAX_CACHE_FILES || total > BglTerrain::MAX_CACHE_BYTES) {
                std::sort(files.begin(), files.end(), [](const File& argLeft, const File& argRight) { return argLeft.time < argRight.time; });
                std::vector<std::tuple<int, int, int, std::string>> evicted;
                std::uintmax_t                                     evictedBytes = 0;
                for (const auto& file : files) {
                    if (kept <= BglTerrain::MAX_CACHE_FILES && total <= BglTerrain::MAX_CACHE_BYTES) {
                        break;
                    }
                    std::error_code removeError;
                    std::filesystem::remove(file.path, removeError);
                    if (removeError) {
                        continue;
                    }
                    --kept;
                    total -= file.bytes;
                    evictedBytes += file.bytes;
                    const auto name = file.path.filename().string();
                    int        level = 0, x = 0, y = 0;
                    if (parseName(name, level, x, y)) {
                        evicted.emplace_back(level, x, y, std::string(BglTerrain::CACHE_URL) + name);
                    }
                }
                spdlog::info("bgl_terrain_evicted files={} bytes={} cache_files={} cache_bytes={}", evicted.size(), evictedBytes, kept, total);
                ViewSupport::onGameThread([evicted = std::move(evicted)]() { forget(evicted); });
            }
            spdlog::info("bgl_terrain_built tiles={} cached={} avg_ms={:.1f} max_ms={:.1f} bytes={} cache_files={} cache_bytes={}", batchTiles,
                batchCached, batchTiles ? batchMs / static_cast<double>(batchTiles) : 0.0, batchMaxMs, batchBytes, kept, total);
        }

        void finish(int argLevel, int argX, int argY, std::string argSrc) {
            auto& entry = entries[key(argLevel, argX, argY)];
            if (argSrc.empty()) {
                entry = {State::Missing, {}};
            } else {
                entry = {State::Ready, argSrc};
            }
            deliver({{argLevel, argX, argY, std::move(argSrc), false}});
        }

        // Worker thread: signs the textures and answers from the cache when the tile's JPEG exists (touching
        // it, for the eviction order), else builds and saves it. Returns the page's URL, or empty on failure.
        std::string resolve(const Job& argJob) {
            const auto      signature = TerrainTile::signature(argJob.colour, argJob.normal);
            const auto      name = fileName(argJob.level, argJob.x, argJob.y, signature);
            std::error_code error;
            if (std::filesystem::is_regular_file(cachePath / name, error)) {
                std::filesystem::last_write_time(cachePath / name, std::filesystem::file_time_type::clock::now(), error);
                ++batchCached;
                return std::string(BglTerrain::CACHE_URL) + name;
            }
            const auto                start = std::chrono::steady_clock::now();
            std::vector<std::uint8_t> jpeg;
            std::string               problem;
            const bool                built = TerrainTile::build(argJob.colour, argJob.normal, jpeg, problem);
            const bool                saved = built && save(argJob, jpeg, name);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (!problem.empty() || (built && !saved)) {
                spdlog::warn("bgl_terrain_tile_problem level={} x={} y={} reason={}", argJob.level, argJob.x, argJob.y,
                    saved || !built ? problem : "write");
            }
            if (!saved) {
                return {};
            }
            ++batchTiles;
            batchMs += ms;
            batchMaxMs = (std::max)(batchMaxMs, ms);
            batchBytes += jpeg.size();
            spdlog::debug("bgl_terrain_tile level={} x={} y={} ms={:.1f} bytes={}", argJob.level, argJob.x, argJob.y, ms, jpeg.size());
            return std::string(BglTerrain::CACHE_URL) + name;
        }

        void work() {
            // WIC, which writes the JPEG, needs COM on this thread.
            const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            if (FAILED(com) && com != RPC_E_CHANGED_MODE) {
                spdlog::warn("bgl_terrain_worker_failed reason=com");
            }
            for (;;) {
                Job job;
                {
                    std::unique_lock lock(queueMutex);
                    queueSignal.wait(lock, [] { return !jobs.empty(); });
                    job = std::move(jobs.front());
                    jobs.pop_front();
                }
                auto src = resolve(job);
                ViewSupport::onGameThread([level = job.level, x = job.x, y = job.y, src = std::move(src)]() mutable { finish(level, x, y, std::move(src)); });
                bool drained = false;
                {
                    std::lock_guard lock(queueMutex);
                    drained = jobs.empty();
                }
                if (drained && (batchTiles > 0 || batchCached > 0)) {
                    trimCache();
                    batchTiles = 0;
                    batchCached = 0;
                    batchMs = 0.0;
                    batchMaxMs = 0.0;
                    batchBytes = 0;
                }
            }
        }

        void enqueue(Job argJob) {
            std::vector<std::tuple<int, int, int>> dropped;
            {
                std::lock_guard lock(queueMutex);
                if (!workerStarted) {
                    try {
                        std::thread(work).detach();
                        workerStarted = true;
                    } catch (const std::system_error&) {
                        spdlog::warn("bgl_terrain_worker_failed reason=thread_start");
                    }
                }
                if (workerStarted) {
                    // Newest first: the page asks for what it shows now.
                    jobs.push_front(std::move(argJob));
                    while (jobs.size() > BglTerrain::MAX_QUEUE) {
                        dropped.emplace_back(jobs.back().level, jobs.back().x, jobs.back().y);
                        jobs.pop_back();
                    }
                } else {
                    dropped.emplace_back(argJob.level, argJob.x, argJob.y);
                }
            }
            queueSignal.notify_one();
            // A dropped tile is forgotten here and the page is told, so it asks again when it needs the tile.
            std::vector<BglTerrain::Tile> retry;
            for (const auto& [level, x, y] : dropped) {
                entries[key(level, x, y)] = {};
                retry.push_back({level, x, y, {}, true});
            }
            if (!retry.empty()) {
                spdlog::info("bgl_terrain_dropped tiles={}", retry.size());
            }
            deliver(retry);
        }

        // Game thread: reads one tile's two textures and hands them to the worker. Returns the bytes read.
        std::size_t readTile(int argLevel, int argX, int argY) {
            const auto start = std::chrono::steady_clock::now();
            const auto base = std::format("Textures\\Terrain\\Tamriel\\Tamriel.{}.{}.{}", argLevel, argX, argY);
            Job        job{argLevel, argX, argY, {}, {}};
            if (!readFile(base + ".dds", job.colour)) {
                entries[key(argLevel, argX, argY)] = {State::Missing, {}};
                deliver({{argLevel, argX, argY, {}, false}});
                return 0;
            }
            if (!readFile(base + "_n.dds", job.normal)) {
                job.normal.clear();
            }
            const auto bytes = job.colour.size() + job.normal.size();
            ++readCount;
            readBytes += bytes;
            readMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            entries[key(argLevel, argX, argY)].state = State::Building;
            enqueue(std::move(job));
            return bytes;
        }

        // Reads waiting tiles until READ_BYTES_PER_TASK is reached, then queues itself again. A cancel
        // changes the generation, which retires every task already queued.
        void readSome(std::uint64_t argGeneration) {
            if (argGeneration != readGeneration) {
                return;
            }
            readScheduled = false;
            std::size_t bytes = 0;
            while (!toRead.empty() && bytes < BglTerrain::READ_BYTES_PER_TASK) {
                const auto [level, x, y] = toRead.front();
                toRead.pop_front();
                bytes += readTile(level, x, y);
            }
            if (!toRead.empty()) {
                readScheduled = true;
                ViewSupport::onGameThread([argGeneration]() { readSome(argGeneration); });
            } else if (readCount > 0) {
                spdlog::info("bgl_terrain_read tiles={} bytes={} avg_ms={:.2f}", readCount, readBytes, readMs / static_cast<double>(readCount));
                readCount = 0;
                readBytes = 0;
                readMs = 0.0;
            }
        }
    }

    void BglTerrain::setSink(Sink argSink) {
        sink = std::move(argSink);
    }

    bool BglTerrain::validRange(int argLevel, int argX0, int argY0, int argX1, int argY1) {
        if (argLevel != 4 && argLevel != 8 && argLevel != 16 && argLevel != 32) {
            return false;
        }
        for (const auto value : {argX0, argY0, argX1, argY1}) {
            if (value % argLevel != 0 || value < MIN_CELL || value > MAX_CELL - argLevel) {
                return false;
            }
        }
        if (argX1 < argX0 || argY1 < argY0) {
            return false;
        }
        const auto count = static_cast<std::size_t>((argX1 - argX0) / argLevel + 1) * static_cast<std::size_t>((argY1 - argY0) / argLevel + 1);
        return count <= MAX_REQUEST;
    }

    void BglTerrain::request(int argLevel, int argX0, int argY0, int argX1, int argY1) {
        if (!validRange(argLevel, argX0, argY0, argX1, argY1) || !ensureCache()) {
            return;
        }
        std::vector<Tile> known;
        for (int x = argX0; x <= argX1; x += argLevel) {
            for (int y = argY0; y <= argY1; y += argLevel) {
                auto& entry = entries[key(argLevel, x, y)];
                if (entry.state == State::Ready) {
                    known.push_back({argLevel, x, y, entry.src, false});
                } else if (entry.state == State::Missing) {
                    known.push_back({argLevel, x, y, {}, false});
                } else if (entry.state == State::Unknown) {
                    entry.state = State::Reading;
                    toRead.emplace_back(argLevel, x, y);
                }
            }
        }
        deliver(known);
        if (!toRead.empty() && !readScheduled) {
            readScheduled = true;
            ViewSupport::onGameThread([generation = readGeneration]() { readSome(generation); });
        }
    }

    void BglTerrain::cancel() {
        ++readGeneration;
        readScheduled = false;
        for (const auto& [level, x, y] : toRead) {
            entries[key(level, x, y)] = {};
        }
        if (!toRead.empty()) {
            spdlog::info("bgl_terrain_read_cancelled tiles={}", toRead.size());
        }
        toRead.clear();
    }
}
