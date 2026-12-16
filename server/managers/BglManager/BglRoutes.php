<?php

/**
 * Gives Background Life travel real walking routes: the navmesh graph the game uploads, and the routes found on it.
 *
 * The CHIM plugin builds the graph of the player's load order once (its
 * navmeshes as nodes, the links an NPC can walk as edges), asks whether the
 * server has its signature and uploads it when not (POST /bgl/nav-graph).
 * store() keeps it with its frames resolved to plugin and FormID; the graph a
 * game reported last is the one routes use.
 *
 * between() returns the route between two catalog locations: its length, the
 * hours a walk takes at BglDrive::WALK_UNITS_PER_GAME_HOUR and its line on the
 * map. A route is found once per graph and pair of locations (BglRouteFinder,
 * a few milliseconds) and cached, also when there is none, so travel, prompts
 * and the courier read it from the cache after that. Without a graph, or when
 * the graph joins no nodes near both places, there is no route and callers
 * keep the straight distance.
 */
declare(strict_types=1);

namespace Chim\Managers\BglManager;

use Chim\Core\Entities\System\BglNavGraph;
use Chim\Core\Entities\System\BglNavRoute;
use Chim\Core\Entities\System\Location;
use Chim\Lib\Logger;
use Chim\Managers\ReferenceResolver\RuntimeId;
use Chim\Managers\ReferenceResolver\RuntimeReferenceResolver;
use InvalidArgumentException;

final class BglRoutes
{
    public const SIGNATURE = '/^[0-9a-f]{16}$/D';
    // The largest upload body and graph accepted. Skyrim with its DLC has about 20,000 navmeshes.
    public const MAX_BODY_BYTES = 8388608;
    public const MAX_NODES = 100000;
    public const MAX_EDGES = 400000;
    public const MAX_FRAMES = 20000;
    public const MAX_PLUGINS = 4096;
    // Farthest a node's coordinate may be from 0 in game units.
    private const MAX_COORDINATE = 4194304;
    // A cached route is found again when an end's map position moved more than this many units.
    private const MOVED_UNITS = 1.0;

    /** @var array<string, BglRouteFinder|null> Finders already built in this process, by graph signature. */
    private static array $finders = [];

    // The newest graph's signature, read once per instance: a prompt asks for up to 25 routes at once.
    private ?string $signature = null;
    private bool $signatureRead = false;

    /**
     * Notes that the game reported a graph; false when the server does not have it and wants the upload.
     *
     * @throws InvalidArgumentException for a malformed signature.
     */
    public function known(string $signature): bool
    {
        if (preg_match(self::SIGNATURE, $signature) !== 1) {
            throw new InvalidArgumentException('signature must be 16 lowercase hexadecimal digits.');
        }

        return BglNavGraph::touch($signature);
    }

    /**
     * Checks and stores an uploaded graph and returns its node and edge counts.
     *
     * Each frame's rid is resolved through the current load order to its
     * plugin and local FormID; one that does not resolve is kept as null, so
     * its nodes still join the graph but no route starts in them.
     *
     * @param array<string, mixed> $input The decoded body: signature, plugins, frames [{rid, interior}], nodes, edges.
     * @return array{nodes: int, edges: int}
     * @throws InvalidArgumentException for a malformed graph.
     */
    public function store(array $input): array
    {
        $signature = $input['signature'] ?? null;
        $plugins = $input['plugins'] ?? null;
        $frames = $input['frames'] ?? null;
        $nodes = $input['nodes'] ?? null;
        $edges = $input['edges'] ?? null;
        if (!is_string($signature) || preg_match(self::SIGNATURE, $signature) !== 1) {
            throw new InvalidArgumentException('signature must be 16 lowercase hexadecimal digits.');
        }
        if (!is_array($plugins) || !array_is_list($plugins) || count($plugins) > self::MAX_PLUGINS
            || array_filter($plugins, static fn (mixed $name): bool => !is_string($name) || $name === '' || strlen($name) > 255) !== []) {
            throw new InvalidArgumentException('plugins must list at most ' . self::MAX_PLUGINS . ' plugin names.');
        }
        if (!is_array($frames) || !array_is_list($frames) || $frames === [] || count($frames) > self::MAX_FRAMES) {
            throw new InvalidArgumentException('frames must list 1 to ' . self::MAX_FRAMES . ' frames.');
        }
        if (!is_array($nodes) || !array_is_list($nodes) || $nodes === [] || count($nodes) % 4 !== 0 || count($nodes) > 4 * self::MAX_NODES) {
            throw new InvalidArgumentException('nodes must be [frame, x, y, z] for 1 to ' . self::MAX_NODES . ' nodes.');
        }
        if (!is_array($edges) || !array_is_list($edges) || count($edges) % 2 !== 0 || count($edges) > 2 * self::MAX_EDGES) {
            throw new InvalidArgumentException('edges must be node pairs, at most ' . self::MAX_EDGES . '.');
        }
        $nodeCount = intdiv(count($nodes), 4);
        foreach ($nodes as $index => $value) {
            $limit = $index % 4 === 0 ? count($frames) - 1 : self::MAX_COORDINATE;
            if (!is_int($value) || $value > $limit || $value < ($index % 4 === 0 ? 0 : -self::MAX_COORDINATE)) {
                throw new InvalidArgumentException("nodes[{$index}] is not a frame index or a coordinate.");
            }
        }
        foreach ($edges as $index => $value) {
            if (!is_int($value) || $value < 0 || $value >= $nodeCount) {
                throw new InvalidArgumentException("edges[{$index}] is not a node index.");
            }
        }
        $resolved = $this->resolveFrames($frames);
        BglNavGraph::store([
            'signature' => $signature,
            'plugins' => $plugins,
            'frames' => $resolved,
            'graph' => json_encode(['nodes' => $nodes, 'edges' => $edges], JSON_THROW_ON_ERROR),
            'node_count' => $nodeCount,
            'edge_count' => intdiv(count($edges), 2),
        ]);
        unset(self::$finders[$signature]);
        Logger::log(Logger::INFO, 'BglRoutes', sprintf('Stored navmesh graph %s: %d nodes, %d edges, %d of %d frames resolved, %d plugins',
            $signature, $nodeCount, intdiv(count($edges), 2), count(array_filter($resolved)), count($resolved), count($plugins)));

        return ['nodes' => $nodeCount, 'edges' => intdiv(count($edges), 2)];
    }

    /**
     * Returns the walking route between two catalog locations on the newest graph, or null when there is none.
     *
     * The points are the two places' map positions as [map worldspace, x, y];
     * both must be on the same map. hours is the walk at
     * BglDrive::WALK_UNITS_PER_GAME_HOUR, never under BglDrive::MIN_ETA_HOURS.
     *
     * @param array{0: int, 1: float, 2: float} $fromPoint
     * @param array{0: int, 1: float, 2: float} $toPoint
     * @return array{length: float, hours: float, points: list<array{0: int, 1: int}>}|null
     */
    public function between(int $fromLocationId, int $toLocationId, array $fromPoint, array $toPoint): ?array
    {
        if ($fromPoint[0] !== $toPoint[0] || $fromLocationId === $toLocationId) {
            return null;
        }
        $signature = $this->newestSignature();
        if ($signature === null) {
            return null;
        }
        $ends = [$fromPoint[0], $fromPoint[1], $fromPoint[2], $toPoint[1], $toPoint[2]];
        $cached = BglNavRoute::find($signature, $fromLocationId, $toLocationId);
        if ($cached !== null && self::sameEnds($cached['ends'], $ends)) {
            return $cached['length'] === null ? null : self::withHours($cached['length'], $cached['points'] ?? []);
        }
        $finder = $this->finder($signature);
        if ($finder === null) {
            return null;
        }
        $started = microtime(true);
        $route = $finder->route($fromPoint[0], $fromPoint[1], $fromPoint[2], $toPoint[1], $toPoint[2]);
        BglNavRoute::store($signature, $fromLocationId, $toLocationId, $ends, $route['length'] ?? null, $route['points'] ?? null);
        Logger::log(Logger::DEBUG, 'BglRoutes', sprintf('Route %d -> %d on %s: %s in %.1f ms', $fromLocationId, $toLocationId, $signature,
            $route === null ? 'none' : round($route['length'] / BglDrive::WALK_UNITS_PER_GAME_HOUR, 1) . ' h', (microtime(true) - $started) * 1000));

        return $route === null ? null : self::withHours($route['length'], $route['points']);
    }

    /**
     * Returns the cached line of the route between two locations on the newest graph, or null; it never searches.
     *
     * @return list<array{0: int, 1: int}>|null
     */
    public function cachedPoints(int $fromLocationId, int $toLocationId): ?array
    {
        $signature = $this->newestSignature();
        $cached = $signature === null ? null : BglNavRoute::find($signature, $fromLocationId, $toLocationId);

        return $cached === null || $cached['length'] === null ? null : $cached['points'];
    }

    /**
     * Returns the signature of the graph a game reported last, read once per instance, or null when there is none.
     */
    private function newestSignature(): ?string
    {
        if (!$this->signatureRead) {
            $this->signature = BglNavGraph::newestSignature();
            $this->signatureRead = true;
        }

        return $this->signature;
    }

    /**
     * Returns the route finder of a graph, built once per process, or null when the graph is gone or cannot be read.
     */
    private function finder(string $signature): ?BglRouteFinder
    {
        if (array_key_exists($signature, self::$finders)) {
            return self::$finders[$signature];
        }
        $started = microtime(true);
        $finder = null;
        $row = BglNavGraph::find($signature);
        try {
            if ($row !== null) {
                $graph = json_decode($row['graph'], true, 4, JSON_THROW_ON_ERROR);
                $finder = new BglRouteFinder($this->frameKeys($row['frames']), $graph['nodes'], $graph['edges']);
                Logger::log(Logger::INFO, 'BglRoutes', sprintf('Loaded navmesh graph %s: %d nodes in %d connected parts, %.0f ms',
                    $signature, $finder->size()['nodes'], $finder->size()['components'], (microtime(true) - $started) * 1000));
            }
        } catch (\JsonException|InvalidArgumentException $exception) {
            Logger::log(Logger::ERROR, 'BglRoutes', "Navmesh graph {$signature} cannot be read: {$exception->getMessage()}");
        }

        return self::$finders[$signature] = $finder;
    }

    /**
     * Returns the map frame each graph frame draws in: the map worldspace of an outdoor frame the catalog knows,
     * else a key of its own, so an interior or an unknown worldspace never shares coordinates with a map.
     *
     * @param list<array{plugin: string, baseid: string, interior: bool}|null> $frames
     * @return list<int|string>
     */
    private function frameKeys(array $frames): array
    {
        $maps = [];
        foreach (Location::allWorldspaces() as $worldspace) {
            $maps[$worldspace['plugin'] . '|' . $worldspace['baseid']] = $worldspace['map_worldspace_id'] ?? $worldspace['worldspace_id'];
        }
        $keys = [];
        foreach ($frames as $index => $frame) {
            $map = $frame === null || $frame['interior'] ? null : ($maps[$frame['plugin'] . '|' . $frame['baseid']] ?? null);
            $keys[] = $map ?? 'frame-' . $index;
        }

        return $keys;
    }

    /**
     * Resolves each uploaded frame {rid, interior} to {plugin, baseid, interior}, or null when it does not resolve.
     *
     * One plugin is looked up per load-order prefix, as frames share a few plugins.
     *
     * @param list<mixed> $frames
     * @return list<array{plugin: string, baseid: string, interior: bool}|null>
     */
    private function resolveFrames(array $frames): array
    {
        $resolver = RuntimeReferenceResolver::createDefault();
        $plugins = [];
        $resolved = [];
        foreach ($frames as $index => $frame) {
            if (!is_array($frame) || !is_bool($frame['interior'] ?? null)) {
                throw new InvalidArgumentException("frames[{$index}] must be {\"rid\", \"interior\"}.");
            }
            $rid = RuntimeId::tryParse($frame['rid'] ?? null);
            if ($rid === null) {
                $resolved[] = null;
                continue;
            }
            $prefix = $rid->pluginPrefix();
            if (!array_key_exists($prefix, $plugins)) {
                $plugins[$prefix] = $resolver->decode($frame['rid'])?->plugin;
            }
            $resolved[] = $plugins[$prefix] === null ? null
                : ['plugin' => $plugins[$prefix], 'baseid' => $rid->localFormId(), 'interior' => $frame['interior']];
        }

        return $resolved;
    }

    /**
     * Tells whether a cached route was found for the same map points, within MOVED_UNITS.
     *
     * @param list<float|int> $cached
     * @param list<float|int> $ends
     */
    private static function sameEnds(array $cached, array $ends): bool
    {
        if (count($cached) !== count($ends) || (int) $cached[0] !== (int) $ends[0]) {
            return false;
        }
        for ($index = 1; $index < count($ends); $index++) {
            if (abs((float) $cached[$index] - (float) $ends[$index]) > self::MOVED_UNITS) {
                return false;
            }
        }

        return true;
    }

    /**
     * Adds the walking hours to a route's length and line.
     *
     * @param list<array{0: int, 1: int}> $points
     * @return array{length: float, hours: float, points: list<array{0: int, 1: int}>}
     */
    private static function withHours(float $length, array $points): array
    {
        return ['length' => $length, 'hours' => round(max(BglDrive::MIN_ETA_HOURS, $length / BglDrive::WALK_UNITS_PER_GAME_HOUR), 2),
            'points' => $points];
    }
}
