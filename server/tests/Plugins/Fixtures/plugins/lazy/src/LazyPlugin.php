<?php

/**
 * Test plugin used by tests/Plugins.
 */
declare(strict_types=1);

namespace ExtFixtures\Lazy;

use Chevo\Managers\PluginManager\Api\PluginInterface;
use Chevo\Managers\PluginManager\Api\PluginRegistrar;
use Chevo\Managers\PluginManager\Api\Hooks;
use Chevo\Tests\Plugins\Support\FixtureLog;
use Chevo\Tests\Plugins\Support\TextPayload;

final class LazyPlugin implements PluginInterface
{
    /**
     * Registers the test handlers.
     */
    public function register(PluginRegistrar $registrar): void
    {
        FixtureLog::$registered[] = 'lazy';
        $registrar->on(Hooks::SAVE_LOADED, static function (): void {
            FixtureLog::$events[] = 'lazy:loaded';
        });
    }
}
