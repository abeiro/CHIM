<?php

declare(strict_types=1);

namespace Chevo\Tests\Plugins;

use Chevo\Core\Entities\System\Npc;
use Chevo\Core\Entities\System\Playthrough;
use Chevo\Managers\PluginManager\Api\Hooks;
use Chevo\Managers\PluginManager\Api\Payload\ContextSectionsPayload;
use Chevo\Managers\PluginManager\Api\Payload\DialogueReplyCompletedEvent;
use Chevo\Managers\PluginManager\DeliveryOutcome;
use Chevo\Managers\PluginManager\PluginFailures;
use Chevo\Managers\PluginManager\PluginHost;
use Chevo\Managers\PluginManager\PluginRegistry;
use Chevo\Managers\PluginManager\ManifestReader;
use Chevo\Tests\SaveState\Support\PostgresTestSchema;
use Chim\TimeAwareness\TimeText;
use PHPUnit\Framework\TestCase;

/**
 * Tests the bundled time-awareness plugin: its sentences, and a talk recorded then told on PostgreSQL.
 */
final class TimeAwarenessTest extends TestCase
{
    private const PLUGINS = __DIR__ . '/../../plugins';
    private const PLAYTHROUGH = '3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77';
    // One game hour and one game day in gamets.
    private const HOUR = 416667;
    private const DAY = 10000000;

    private ?PostgresTestSchema $schema = null;

    private string $registryFile;

    /** @var list<array{string, string}> */
    private array $failures = [];

    public static function setUpBeforeClass(): void
    {
        // The host registers this autoloader too; the unit tests below run without a host.
        spl_autoload_register(static function (string $class): void {
            $prefix = 'Chim\\TimeAwareness\\';
            $file = self::PLUGINS . '/time-awareness/src/' . substr($class, strlen($prefix)) . '.php';
            if (str_starts_with($class, $prefix) && is_file($file)) {
                require_once $file;
            }
        });
    }

    protected function tearDown(): void
    {
        $this->schema?->drop();
        if (isset($this->registryFile)) {
            @unlink($this->registryFile);
        }
    }

    public function testTheSentenceFollowsTheTimeSinceTheLastTalk(): void
    {
        $now = 1000 * self::DAY;
        $say = static fn (int $first, int $last, int $minHours = 25, string $language = 'en'): ?string
            => TimeText::describe($now - $first, $now - $last, $now, 'Lydia', 'Dragonborn', $minHours, $language);

        self::assertSame('Lydia talks to Dragonborn for the first time.', $say(intdiv(self::HOUR, 4), 0));
        self::assertSame('Lydia and Dragonborn spoke for the first time less than one hour ago.', $say(intdiv(self::HOUR, 2), 0));
        self::assertNull($say(100 * self::DAY, 24 * self::HOUR));
        self::assertSame('Lydia and Dragonborn last spoke 30 hours ago.', $say(100 * self::DAY, 30 * self::HOUR));
        self::assertNull($say(100 * self::DAY, 30 * self::HOUR, 48));
        self::assertSame('Lydia and Dragonborn last spoke 4 days ago.', $say(100 * self::DAY, 4 * self::DAY));
        self::assertSame('Lydia and Dragonborn last spoke a few weeks ago.', $say(100 * self::DAY, 20 * self::DAY));
        self::assertSame('Lydia and Dragonborn last spoke a few months ago.', $say(500 * self::DAY, 200 * self::DAY));
        self::assertSame('Lydia and Dragonborn last spoke years ago.', $say(900 * self::DAY, 400 * self::DAY));
        self::assertSame('Lydia y Dragonborn hablaron hace 4 días.', $say(100 * self::DAY, 4 * self::DAY, 25, 'es'));
        self::assertSame('Lydia and Dragonborn last spoke 4 days ago.', $say(100 * self::DAY, 4 * self::DAY, 25, 'xx'));
        self::assertNull(TimeText::describe(10, 5000, 100, 'Lydia', 'Dragonborn', 25, 'en'), 'A loaded older save says nothing.');
    }

    public function testATalkIsRecordedOnTheNpcAndToldInTheNextDialogue(): void
    {
        $host = $this->host();
        $npc = $this->addNpc('Lydia');
        $start = 50 * self::DAY;
        Playthrough::recordSave(self::PLAYTHROUGH, $start, 50);

        self::assertSame([], $this->sections($host, $npc, $start, null), 'An NPC never seen talking gets nothing.');

        self::assertSame(DeliveryOutcome::Delivered, $host->deliver('time-awareness', Hooks::DIALOGUE_REPLY_COMPLETED, $this->reply($npc, null, $start)));
        self::assertSame(
            ['time-awareness' => ['last_gamets' => $start, 'first_gamets' => $start]],
            json_decode((string) $this->schema?->connection->fetchOne('SELECT plugins_data FROM core_npc WHERE character_id = ?', [$npc]), true)
        );
        self::assertSame(
            [['name' => 'time_since_last_talk', 'after' => 'character', 'lines' => ['Lydia talks to Dragonborn for the first time.']]],
            $this->sections($host, $npc, $start + intdiv(self::HOUR, 10), null)
        );

        $host->deliver('time-awareness', Hooks::DIALOGUE_REPLY_COMPLETED, $this->reply($npc, null, $start + 2 * self::HOUR));
        self::assertSame(
            ['Lydia and Dragonborn last spoke 4 days ago.'],
            $this->sections($host, $npc, $start + 2 * self::HOUR + 4 * self::DAY, null)[0]['lines']
        );
        self::assertSame([], $this->sections($host, $npc, $start + 2 * self::HOUR + 4 * self::DAY, 99), 'Talk started by another NPC.');
        Playthrough::recordSave('a0000000-0000-4000-8000-000000000001', $start, 50);
        self::assertSame(DeliveryOutcome::Delivered, $host->deliver('time-awareness', Hooks::DIALOGUE_REPLY_COMPLETED, $this->reply($npc, null, $start)));
        self::assertNull($this->schema?->connection->fetchOne('SELECT plugins_data FROM core_npc WHERE character_id = ?', [$npc]));
        self::assertSame([], $this->failures);
    }

    public function testTalksBetweenNpcsAreNotRecorded(): void
    {
        $host = $this->host();
        $npc = $this->addNpc('Faendal');

        $host->deliver('time-awareness', Hooks::DIALOGUE_REPLY_COMPLETED, $this->reply($npc, 42, self::DAY));

        self::assertNull($this->schema?->connection->fetchOne('SELECT plugins_data FROM core_npc WHERE character_id = ?', [$npc]));
    }

    /**
     * Builds a host with the bundled plugin enabled, on a temporary PostgreSQL schema.
     */
    private function host(): PluginHost
    {
        $this->schema = PostgresTestSchema::create();
        if ($this->schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        $this->registryFile = sys_get_temp_dir() . '/chevo-registry-' . bin2hex(random_bytes(4)) . '.php';
        $manifest = (new ManifestReader())->read(self::PLUGINS . '/time-awareness');
        PluginRegistry::build([$manifest], [], self::PLUGINS)->writeTo($this->registryFile);
        $failures = new class ($this) implements PluginFailures {
            public function __construct(private readonly TimeAwarenessTest $test)
            {
            }

            public function record(string $id, string $error): bool
            {
                $this->test->countFailure($id, $error);

                return false;
            }
        };

        return new PluginHost(PluginRegistry::load($this->registryFile), self::PLUGINS, $failures);
    }

    /**
     * Records a failure reported to the fake counter.
     */
    public function countFailure(string $id, string $error): void
    {
        $this->failures[] = [$id, $error];
    }

    /**
     * Returns the plugin sections the host adds for one dialogue.
     *
     * @return list<array{name: string, after: string, lines: list<string>}>
     */
    private function sections(PluginHost $host, int $npc, int $gamets, ?int $speakerCharacterId): array
    {
        return $host->filter(
            Hooks::DIALOGUE_CONTEXT_SECTIONS,
            new ContextSectionsPayload(self::PLAYTHROUGH, $npc, $gamets, null, [], 'Lydia', $speakerCharacterId, 'Dragonborn')
        )->pluginSections();
    }

    /**
     * Builds the event of a completed reply of an NPC.
     */
    private function reply(int $npc, ?int $speakerCharacterId, int $gamets): DialogueReplyCompletedEvent
    {
        return new DialogueReplyCompletedEvent('req', self::PLAYTHROUGH, $speakerCharacterId, $npc, 'Hello.', ['message' => 'Hello.'], $gamets);
    }

    /**
     * Registers an NPC and returns its character_id.
     */
    private function addNpc(string $name): int
    {
        return Npc::registerActor(0, $name, 'skyrim.esm', strtoupper(substr(md5($name), 0, 8)), null, null, null, null, null)['character_id'];
    }
}
