<?php

declare(strict_types=1);

namespace Chevo\Tests\Plugins;

use Chevo\Core\Entities\System\Plugin;
use Chevo\Core\Entities\System\PluginData;
use Chevo\Managers\PluginManager\PluginManager;
use Chevo\Managers\PluginManager\PluginState;
use Chevo\Managers\PluginManager\PluginSync;
use Chevo\Managers\PluginManager\ManifestReader;
use Chevo\Tests\Plugins\Support\FixtureLog;
use Chevo\Tests\SaveState\Support\PostgresTestSchema;
use PHPUnit\Framework\TestCase;

/**
 * Installing plugins from the game mod: sync, upload and install, full sync and the sticky "off" states.
 */
final class PluginSyncTest extends TestCase
{
    private const LEDGER = __DIR__ . '/Fixtures/plugins/ledger';

    private ?PostgresTestSchema $schema = null;

    private string $workDirectory;

    private PluginManager $manager;

    private PluginSync $sync;

    protected function setUp(): void
    {
        $this->schema = PostgresTestSchema::create();
        if ($this->schema === null) {
            $this->markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        FixtureLog::reset();
        $this->workDirectory = sys_get_temp_dir() . '/chevo-plugin-sync-' . bin2hex(random_bytes(4));
        mkdir($this->workDirectory . '/plugins', 0775, true);
        $this->manager = new PluginManager(
            $this->workDirectory . '/plugins',
            $this->workDirectory . '/cache/plugins.php',
            new ManifestReader(),
            storeDirectory: $this->workDirectory . '/store'
        );
        $this->sync = new PluginSync($this->manager);
    }

    protected function tearDown(): void
    {
        $this->schema?->drop();
        if (isset($this->workDirectory)) {
            PluginManager::removeTree($this->workDirectory);
        }
    }

    public function testANewModPluginIsUploadedInstalledAndEnabledAndAResyncSendsNothing(): void
    {
        $mod = $this->modCopy('1.0.0');

        $status = $this->deliver($mod);

        self::assertSame('enabled', $status['state']);
        self::assertSame('mod', $status['source']);
        self::assertSame(['0001_create_entries'], PluginData::appliedMigrations('ledger'));
        self::assertStringStartsWith($this->workDirectory . '/store/ledger/', (string) Plugin::find('ledger')?->getStorePath());
        $answer = $this->sync->sync($this->request([$mod]));
        self::assertSame([], $answer['need']);
        self::assertSame('enabled', $answer['status']->ledger['state']);
    }

    public function testAnPluginMissingFromTheGameIsDisabledWithItsDataAndComesBack(): void
    {
        $mod = $this->modCopy('1.0.0');
        $this->deliver($mod);

        $this->sync->sync($this->request([]));

        $row = Plugin::find('ledger');
        self::assertSame(PluginState::Disabled->value, $row?->getState());
        self::assertSame('absent', $row?->getStateReason());
        self::assertSame(1, (int) $this->schema?->connection->fetchOne('SELECT COUNT(*) FROM plugin_ledger_entries'));
        self::assertSame('enabled', $this->sync->sync($this->request([$mod]))['status']->ledger['state']);
    }

    public function testSyncNeverSwitchesBackOnWhatTheUserOrChevoSwitchedOff(): void
    {
        $this->deliver($this->modCopy('1.0.0'));
        $this->manager->disable('ledger');

        $status = $this->deliver($this->modCopy('1.1.0'));

        self::assertSame('user_disabled', $status['state']);
        self::assertSame('1.1.0', Plugin::find('ledger')?->getVersion());

        $this->manager->enable('ledger');
        for ($failure = 0; $failure < PluginManager::MAX_FAILURES; $failure++) {
            $this->manager->record('ledger', 'broken');
        }
        $answer = $this->sync->sync($this->request([$this->modCopy('1.1.0')]));
        self::assertSame([], $answer['need']);
        self::assertSame(['state' => 'failed', 'reason' => 'auto_disabled'], array_intersect_key(
            $answer['status']->ledger,
            ['state' => 0, 'reason' => 0]
        ));
    }

    public function testADowngradeWithoutTheUndoFileIsRefusedAndKeepsTheData(): void
    {
        $this->deliver($this->modCopy('1.1.0'));

        $status = $this->deliver($this->modCopy('1.0.0'));

        self::assertSame(['state' => 'incompatible', 'reason' => 'cannot_downgrade'], array_intersect_key($status, ['state' => 0, 'reason' => 0]));
        self::assertSame(['0001_create_entries', '0002_add_seen'], PluginData::appliedMigrations('ledger'));
        self::assertSame('1.1.0', Plugin::find('ledger')?->getVersion());
        // API 1.9.2: the newer copy keeps running, and the refused folder is not asked for again.
        self::assertSame(PluginState::Enabled->value, Plugin::find('ledger')?->getState());
        $again = $this->sync->sync($this->request([$this->modCopy('1.0.0')]));
        self::assertSame([], $again['need']);
        self::assertSame('cannot_downgrade', $again['status']->ledger['reason']);
        // Back on the installed folder, the refusal and its error are forgotten.
        self::assertSame('enabled', $this->sync->sync($this->request([$this->modCopy('1.1.0')]))['status']->ledger['state']);
        self::assertNull(Plugin::find('ledger')?->getLastError());
        self::assertNull($this->manager->problems()->find('ledger'));
    }

    public function testProblemsTheGameFindsAreSavedAndForgottenWhenTheFolderIsFine(): void
    {
        $request = $this->request([$this->modCopy('1.0.0')]);
        $request['plugins'][0] = ['id' => 'ledger', 'version' => '1.0.0', 'folder_hash' => '', 'missing' => [], 'error' => 'bad_manifest'];
        $this->sync->sync($request);
        self::assertSame('bad_manifest', $this->manager->problems()->gameProblems()[0]['reason'] ?? null);

        $saved = $this->sync->reportProblem(['type' => 'plugins.problem', 'sync' => 1, 'id' => 'ledger', 'version' => '1.0.0', 'reason' => 'upload_failed']);
        self::assertSame('failed', $saved['status']['state']);
        self::assertSame('upload_failed', $this->manager->problems()->gameProblems()[0]['reason'] ?? null);

        $this->deliver($this->modCopy('1.0.0'));
        self::assertSame([], $this->manager->problems()->gameProblems());
    }

    /**
     * Copies the ledger fixture as the game's folder at a version; 1.0.0 lacks the second migration.
     */
    private function modCopy(string $version): string
    {
        $folder = $this->workDirectory . '/game-' . $version . '/ledger';
        if (is_dir($folder)) {
            return $folder;
        }
        mkdir($folder . '/migrations', 0775, true);
        mkdir($folder . '/src', 0775, true);
        foreach (['plugin.json', 'src/LedgerPlugin.php', 'migrations/0001_create_entries.sql',
            'migrations/0001_create_entries.down.sql', 'migrations/0002_add_seen.sql'] as $path) {
            copy(self::LEDGER . '/' . $path, $folder . '/' . $path);
        }
        if ($version === '1.0.0') {
            unlink($folder . '/migrations/0002_add_seen.sql');
        }
        file_put_contents($folder . '/plugin.json', str_replace('"1.0.0"', "\"{$version}\"", (string) file_get_contents($folder . '/plugin.json')));

        return $folder;
    }

    /**
     * Plays the game's side for one folder: sync, file list, the files chevo asks for, install. Returns the install status.
     *
     * @return array<string, mixed>
     */
    private function deliver(string $folder): array
    {
        $described = PluginSync::describeFolder($folder);
        $answer = $this->sync->sync($this->request([$folder]));
        if (!in_array('ledger', $answer['need'], true)) {
            return $answer['status']->ledger;
        }
        $hash = $described['folder_hash'];
        $upload = $this->sync->upload('ledger', $hash, PluginSync::LIST_PATH, 0, $described['list']);
        foreach ($upload['need_files'] as $path) {
            self::assertTrue($this->sync->upload('ledger', $hash, $path, 0, (string) file_get_contents($folder . '/' . $path))['complete']);
        }

        return $this->sync->install('ledger', $hash)['status'];
    }

    /**
     * Builds the game's sync request for some ledger folders (at most one).
     *
     * @param list<string> $folders
     * @return array<string, mixed>
     */
    private function request(array $folders): array
    {
        $plugins = [];
        foreach ($folders as $folder) {
            $described = PluginSync::describeFolder($folder);
            $manifest = json_decode((string) file_get_contents($folder . '/plugin.json'), true);
            $plugins[] = [
                'id' => 'ledger',
                'version' => $manifest['version'],
                'folder_hash' => $described['folder_hash'],
                'files' => $described['files'],
                'size' => $described['size'],
                'missing' => [],
                'error' => null,
            ];
        }

        return ['type' => 'plugins.sync', 'sync' => 1, 'dll' => 'test', 'profile_name' => '', 'plugins' => $plugins];
    }
}
