<?php

/**
 * Stores deferred events in core_plugin_events; the queue every chim process uses.
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager;

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\PluginEvent;
use DateTimeImmutable;
use DateTimeZone;

final class DatabaseEventQueue implements PluginEventQueue
{
    /**
     * Adds a row for the plugin, deliverable right away.
     *
     * @param array<string, mixed> $payload
     */
    public function push(string $pluginId, string $hook, array $payload): void
    {
        Database::boot();
        PluginEvent::enqueue($pluginId, $hook, $payload, new DateTimeImmutable('now', new DateTimeZone('UTC')));
    }
}
