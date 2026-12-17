<?php

/**
 * Provides application-facing operations for the routes cached on a navmesh graph between two catalog locations.
 */
declare(strict_types=1);

namespace Chim\Core\Entities\System;

use Chim\Core\DbManager\Dao\BglNavDAO;
use Chim\Core\Entities\Base\AbstractBglNavRoute;

class BglNavRoute extends AbstractBglNavRoute
{
    /**
     * Returns the cached route between two locations on one graph, or null when it was never looked for.
     *
     * @return array{ends: list<float|int>, length: ?float, points: ?list<array{0: int, 1: int}>}|null
     */
    public static function find(string $signature, int $fromLocationId, int $toLocationId): ?array
    {
        return BglNavDAO::findRoute($signature, $fromLocationId, $toLocationId);
    }

    /**
     * Caches the route between two locations on one graph; a null length records that there is none.
     *
     * @param list<float|int> $ends
     * @param list<array{0: int, 1: int}>|null $points
     */
    public static function store(string $signature, int $fromLocationId, int $toLocationId, array $ends, ?float $length, ?array $points): void
    {
        BglNavDAO::storeRoute($signature, $fromLocationId, $toLocationId, $ends, $length, $points);
    }
}
