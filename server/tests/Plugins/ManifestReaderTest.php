<?php

declare(strict_types=1);

namespace Chim\Tests\Plugins;

use Chim\Managers\PluginManager\InvalidManifestException;
use Chim\Managers\PluginManager\ManifestReader;
use PHPUnit\Framework\TestCase;

final class ManifestReaderTest extends TestCase
{
    private const FIXTURES = __DIR__ . '/Fixtures/plugins';

    public function testValidManifestIsRead(): void
    {
        $manifest = (new ManifestReader())->read(self::FIXTURES . '/alpha');

        self::assertSame('alpha', $manifest->id);
        self::assertSame('1.0.0', $manifest->version);
        self::assertSame(['tts.text', 'save.created'], $manifest->hooks);
        self::assertSame(['suffix' => ' alpha'], $manifest->defaultSettings());
        self::assertSame(realpath(self::FIXTURES . '/alpha/src'), $manifest->autoload['ExtFixtures\\Alpha\\']);
        self::assertNull($manifest->incompatibility('2.0.0', '8.3.6'));
        self::assertNotNull($manifest->incompatibility('1.15.0', '8.3.6'));
        self::assertNotNull($manifest->incompatibility('2.0.0', '8.2.0'));
        self::assertNull($manifest->page);
    }

    public function testEveryProblemIsReportedTogether(): void
    {
        try {
            (new ManifestReader())->read(self::FIXTURES . '/bad-manifest');
            self::fail('The manifest should have been refused.');
        } catch (InvalidManifestException $exception) {
            $problems = implode("\n", $exception->problems);
            self::assertStringContainsString('Unknown field "colour"', $problems);
            self::assertStringContainsString('"id" must be lowercase', $problems);
            self::assertStringContainsString('"name" is required', $problems);
            self::assertStringContainsString('"version" must be a SemVer version', $problems);
            self::assertStringContainsString('"entry" must be a fully qualified class name', $problems);
            self::assertStringContainsString('reserved for chim', $problems);
            self::assertStringContainsString('"dialogue.made.up", which is not a hook', $problems);
            self::assertStringContainsString('Setting "limit" has a default that is not a integer', $problems);
            // Plugin API 2 has no "provides", "permissions", "pages" or per-NPC settings.
            self::assertStringContainsString('Unknown field "provides"', $problems);
            self::assertStringContainsString('Unknown field "pages"', $problems);
            self::assertStringContainsString('Setting "mood" has unknown field "per_profile"', $problems);
            self::assertStringContainsString('"page" needs a "title"', $problems);
            self::assertStringContainsString('"page" needs a "url" inside the plugin\'s web/ folder', $problems);
            self::assertStringContainsString('"page" must give "frame" as shell or none', $problems);
            self::assertStringContainsString('"requires.game_api_level" must be a whole number', $problems);
            self::assertStringContainsString('"game_events" lists "weather"', $problems);
            self::assertStringNotContainsString('lists "memory"', $problems);
        }
    }

    public function testIdMustMatchTheFolder(): void
    {
        $directory = sys_get_temp_dir() . '/chim-manifest-' . bin2hex(random_bytes(4)) . '/other-name';
        mkdir($directory . '/src', 0777, true);
        copy(self::FIXTURES . '/alpha/plugin.json', $directory . '/plugin.json');

        try {
            (new ManifestReader())->read($directory);
            self::fail('The manifest should have been refused.');
        } catch (InvalidManifestException $exception) {
            self::assertStringContainsString('the folder is "other-name"', implode(' ', $exception->problems));
        } finally {
            unlink($directory . '/plugin.json');
            rmdir($directory . '/src');
            rmdir($directory);
            rmdir(dirname($directory));
        }
    }

    public function testOfferedNamesComeFromTheirObjectsAndEventSwitchesAreDerived(): void
    {
        // Plugin API 2: the actions, workers and event types are named by their objects, and chim adds a
        // missing include_<event> switch itself.
        $directory = sys_get_temp_dir() . '/chim-manifest-' . bin2hex(random_bytes(4)) . '/omens';
        mkdir($directory . '/src', 0777, true);
        $data = json_decode((string) file_get_contents(self::FIXTURES . '/omens/plugin.json'), true);
        unset($data['settings']['include_omen_noted']);
        $data['actions'] = ['ReadOmen' => ['cooldown_seconds' => 5]];
        $data['workers'] = ['omens-tidy' => ['interval_seconds' => 60]];
        $data['requires'] = ['game_api_level' => 0];
        file_put_contents($directory . '/plugin.json', json_encode($data));

        try {
            $manifest = (new ManifestReader())->read($directory);
            self::assertSame(['omen_seen', 'omen_noted'], $manifest->provides['context_event_types']);
            self::assertSame(['ReadOmen'], $manifest->provides['actions']);
            self::assertSame(['omens-tidy'], $manifest->provides['workers']);
            self::assertSame(['type' => 'boolean', 'default' => true], array_intersect_key(
                $manifest->settings['include_omen_noted'],
                ['type' => true, 'default' => true]
            ));
            self::assertSame(0, $manifest->gameApiLevel);
        } finally {
            unlink($directory . '/plugin.json');
            rmdir($directory . '/src');
            rmdir($directory);
            rmdir(dirname($directory));
        }
    }

    public function testMissingManifestIsReported(): void
    {
        $this->expectException(InvalidManifestException::class);
        (new ManifestReader())->read(self::FIXTURES . '/does-not-exist');
    }
}
