<?php

/**
 * Access to a plugin's own tables, all named plugin_<id in snake_case>__<name>.
 *
 * The tables are created by the SQL files in the plugin's migrations/
 * folder, run on install and upgrade. They are not part of the save
 * timeline: rows that depend on the game should carry the playthrough_id
 * and gamets, and the plugin removes what a loaded save made untrue
 * (save.loaded). Queries go to chim's PostgreSQL database; use parameters,
 * never values pasted into SQL.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api;

use InvalidArgumentException;

interface PluginDatabase
{
    /**
     * Returns the full name of one of the plugin's tables, such as "plugin_time_awareness_talks" for "talks".
     *
     * @throws InvalidArgumentException When the name is not lowercase snake_case.
     */
    public function table(string $name): string;

    /**
     * Runs a query and returns every row as column => value.
     *
     * @param array<int|string, mixed> $parameters
     * @return list<array<string, mixed>>
     */
    public function fetchAll(string $sql, array $parameters = []): array;

    /**
     * Runs a query and returns its first row, or null.
     *
     * @param array<int|string, mixed> $parameters
     * @return array<string, mixed>|null
     */
    public function fetchOne(string $sql, array $parameters = []): ?array;

    /**
     * Runs an INSERT, UPDATE or DELETE and returns the number of rows changed.
     *
     * @param array<int|string, mixed> $parameters
     */
    public function execute(string $sql, array $parameters = []): int;

    /**
     * Runs a callable in one transaction: everything it wrote is kept, or nothing when it throws.
     *
     * @template T
     * @param callable(): T $work
     * @return T
     */
    public function transactional(callable $work): mixed;
}
