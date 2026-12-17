<?php

declare(strict_types=1);

namespace Chim\Tests\Plugins;

use Chim\Drivers\Stt\OpenMicRateLimit;
use Chim\Managers\PluginManager\InvalidManifestException;
use Chim\Managers\PluginManager\ManifestReader;
use Chim\Managers\PluginManager\PluginAsks;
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

    public function testAsksAreCheckedAndAnsweredWithoutAModelForBadCalls(): void
    {
        // Plugin API 2.1: content.asks needs no PHP; a broken ask refuses the manifest, and bad calls never reach a model.
        $directory = sys_get_temp_dir() . '/chim-manifest-' . bin2hex(random_bytes(4)) . '/asker';
        mkdir($directory . '/assets', 0777, true);
        file_put_contents($directory . '/assets/worthy.md', "Is {{priest}} pleased?\n");
        $manifest = ['id' => 'asker', 'name' => 'Asker', 'version' => '1.0.0', 'api' => '^2.1',
            'settings' => ['model' => ['type' => 'llm_connector', 'default' => 0, 'label' => 'Model']],
            'content' => ['asks' => 'assets/asks.json']];
        file_put_contents($directory . '/plugin.json', json_encode($manifest));
        $asks = ['asks' => [
            ['name' => 'worthy', 'kind' => 'decide', 'prompt' => 'assets/worthy.md'],
            ['name' => 'bless', 'kind' => 'talk', 'prompt' => 'assets/worthy.md', 'connector' => 'model', 'max_words' => 20],
        ]];
        file_put_contents($directory . '/assets/asks.json', json_encode($asks));

        try {
            $read = (new ManifestReader())->read($directory);
            self::assertSame('assets/asks.json', $read->content['asks']);
            $problems = [];
            $checked = PluginAsks::read($directory . '/assets/asks.json', 'asks', $directory, $read->settings, $problems);
            self::assertSame(['yes', 'no'], $checked['worthy']['options']);
            self::assertSame('no', $checked['worthy']['fallback']);

            $plugin = ['settings' => ['model' => 0], 'asks' => $checked];
            $limit = new OpenMicRateLimit($directory . '/rate.json');
            self::assertSame(404, PluginAsks::answer('asker', $plugin, 'missing', [], $limit)->status);
            self::assertSame(['error' => 'missing_arg'], PluginAsks::answer('asker', $plugin, 'worthy', [], $limit)->body);
            self::assertSame(['error' => 'bad_args'], PluginAsks::answer('asker', $plugin, 'worthy', ['priest' => ['x']], $limit)->body);

            $asks['asks'][] = ['name' => 'worthy', 'kind' => 'talk', 'prompt' => 'assets/none.md', 'connector' => 'suffix'];
            file_put_contents($directory . '/assets/asks.json', json_encode($asks));
            try {
                (new ManifestReader())->read($directory);
                self::fail('A broken ask must refuse the manifest.');
            } catch (InvalidManifestException $exception) {
                self::assertStringContainsString('name worthy is listed twice', $exception->getMessage());
            }
        } finally {
            array_map('unlink', glob($directory . '/assets/*') ?: []);
            array_map('unlink', glob($directory . '/*.json') ?: []);
            rmdir($directory . '/assets');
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
