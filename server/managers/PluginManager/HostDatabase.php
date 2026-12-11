<?php

/**
 * The PluginDatabase of one plugin: SQL on chevo's connection for its own tables.
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager;

use Chevo\Core\DbManager\Database;
use Chevo\Core\Entities\System\PluginData;
use Chevo\Managers\PluginManager\Api\PluginApi;
use Chevo\Managers\PluginManager\Api\PluginDatabase;
use InvalidArgumentException;

final class HostDatabase implements PluginDatabase
{
    /**
     * Keeps the id whose table prefix this database uses.
     */
    public function __construct(private readonly string $pluginId)
    {
    }

    /**
     * Returns the full table name for a short name.
     *
     * @throws InvalidArgumentException When the name is not lowercase snake_case.
     */
    public function table(string $name): string
    {
        if (preg_match('/^[a-z][a-z0-9_]{0,40}$/', $name) !== 1) {
            throw new InvalidArgumentException("'{$name}' is not a table name; use lowercase snake_case.");
        }

        return PluginApi::tablePrefix($this->pluginId) . $name;
    }

    /**
     * Runs a query and returns every row.
     *
     * @param array<int|string, mixed> $parameters
     * @return list<array<string, mixed>>
     */
    public function fetchAll(string $sql, array $parameters = []): array
    {
        Database::boot();

        return PluginData::fetchAll($sql, $parameters);
    }

    /**
     * Runs a query and returns its first row, or null.
     *
     * @param array<int|string, mixed> $parameters
     * @return array<string, mixed>|null
     */
    public function fetchOne(string $sql, array $parameters = []): ?array
    {
        return $this->fetchAll($sql, $parameters)[0] ?? null;
    }

    /**
     * Runs a statement and returns the number of rows changed.
     *
     * @param array<int|string, mixed> $parameters
     */
    public function execute(string $sql, array $parameters = []): int
    {
        Database::boot();

        return PluginData::execute($sql, $parameters);
    }

    /**
     * Runs a callable in one transaction.
     *
     * @template T
     * @param callable(): T $work
     * @return T
     */
    public function transactional(callable $work): mixed
    {
        Database::boot();

        return PluginData::transactional($work);
    }
}
