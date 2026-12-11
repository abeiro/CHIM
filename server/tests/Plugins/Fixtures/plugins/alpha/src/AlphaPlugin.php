<?php

/**
 * Test plugin used by tests/Plugins.
 */
declare(strict_types=1);

namespace ExtFixtures\Alpha;

use Chevo\Managers\PluginManager\Api\PluginInterface;
use Chevo\Managers\PluginManager\Api\PluginRegistrar;
use Chevo\Managers\PluginManager\Api\Hooks;
use Chevo\Tests\Plugins\Support\FixtureLog;
use Chevo\Tests\Plugins\Support\TextPayload;

final class AlphaPlugin implements PluginInterface
{
    /**
     * Registers the test handlers.
     */
    public function register(PluginRegistrar $registrar): void
    {
        FixtureLog::$registered[] = 'alpha';
        $suffix = (string) $registrar->context()->setting('suffix');
        $registrar->filter(Hooks::TTS_TEXT, static fn (TextPayload $payload): TextPayload => $payload->append($suffix));
        $registrar->on(Hooks::SAVE_CREATED, static function (): void {
            FixtureLog::$events[] = 'alpha:saved';
        });
    }
}
