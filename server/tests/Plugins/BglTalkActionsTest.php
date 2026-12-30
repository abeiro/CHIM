<?php

declare(strict_types=1);

namespace Chim\Tests\Plugins;

use Chim\Managers\BglManager\BglConversation;
use Chim\Managers\PluginManager\Api\Hooks;
use Chim\Managers\PluginManager\Api\Payload\BglTalkActionPayload;
use Chim\Managers\PluginManager\Api\Payload\BglTalkActionsPayload;
use Chim\Managers\PluginManager\Api\TurnKind;
use Chim\Managers\PluginManager\BglTalkActions;
use Chim\Managers\PluginManager\ManifestReader;
use Chim\Managers\PluginManager\PluginFailures;
use Chim\Managers\PluginManager\PluginHost;
use Chim\Managers\PluginManager\PluginRegistry;
use Chim\Tests\Plugins\Support\FixtureLog;
use InvalidArgumentException;
use PHPUnit\Framework\TestCase;

/**
 * The actions plugins offer after a Background Life talk: the payloads, the host's handling and the conversation's answer.
 */
final class BglTalkActionsTest extends TestCase
{
    private const FIXTURES = __DIR__ . '/Fixtures/plugins';
    private const FIRST = ['characterId' => null, 'name' => 'Lydia'];
    private const SECOND = ['characterId' => null, 'name' => 'Farengar'];

    private string $registryFile;

    protected function setUp(): void
    {
        $this->registryFile = sys_get_temp_dir() . '/chim-registry-' . bin2hex(random_bytes(4)) . '.php';
        FixtureLog::reset();
    }

    protected function tearDown(): void
    {
        @unlink($this->registryFile);
    }

    public function testBothHooksAreFiltersOfTheConversationTurnKind(): void
    {
        self::assertSame(Hooks::FILTER, Hooks::kindOf(Hooks::BGL_TALK_ACTIONS));
        self::assertSame(Hooks::FILTER, Hooks::kindOf(Hooks::BGL_TALK_ACTION));
        $offers = new BglTalkActionsPayload('p', 1, self::FIRST, self::SECOND);
        $run = new BglTalkActionPayload('p', 1, 'x', self::FIRST, self::SECOND);

        self::assertSame(TurnKind::BGL_CONVERSATION, $offers->turnKind());
        self::assertSame(TurnKind::BGL_CONVERSATION, $run->turnKind());
    }

    public function testOffersKeepToTheirLimits(): void
    {
        $talk = new BglTalkActionsPayload('p', 1, self::FIRST, self::SECOND);
        $one = $talk->offer('share_a_meal', "  They sit\n down to eat.  ");

        self::assertSame([], $talk->offered, 'an offer returns a copy');
        self::assertSame([['name' => 'share_a_meal', 'description' => 'They sit down to eat.']], $one->offered);
        foreach ([['Bad Name', 'x'], ['', 'x'], ['ok', ''], ['ok', str_repeat('x', 301)], ['share_a_meal', 'again']] as [$name, $description]) {
            try {
                $one->offer($name, $description);
                self::fail("'{$name}' was accepted");
            } catch (InvalidArgumentException) {
                self::assertTrue(true);
            }
        }
        $full = $one->offer('b', 'b')->offer('c', 'c');
        $this->expectException(InvalidArgumentException::class);
        $full->offer('d', 'd');
    }

    public function testWhatHappenedAndRefusalsAreChecked(): void
    {
        $run = new BglTalkActionPayload('p', 1, 'share_a_meal', self::FIRST, self::SECOND);

        self::assertSame('They ate.', $run->happened(" They\nate. ")->happened);
        self::assertNull($run->happened('They ate.')->refuse('not_hungry')->happened);
        self::assertSame('not_hungry', $run->refuse('not_hungry')->refusal);
        foreach ([fn () => $run->happened(''), fn () => $run->happened(str_repeat('x', 301)), fn () => $run->happened("a\x07b"), fn () => $run->refuse('Not Today')] as $bad) {
            try {
                $bad();
                self::fail('A wrong value was accepted.');
            } catch (InvalidArgumentException) {
                self::assertTrue(true);
            }
        }
    }

    public function testAPluginOffersAndThenSaysWhatHappened(): void
    {
        $host = $this->host(['talker']);

        $offers = BglTalkActions::offers('play', 5000, self::FIRST, self::SECOND, 'Dragonsreach', 7, $host, true);

        self::assertSame(['share_a_meal' => ['plugin' => 'talker', 'description' => 'They sit down to eat together.']], $offers);
        self::assertSame(['talker:["Dragonsreach",7,[],true]'], FixtureLog::$events, 'unknown NPCs have no relations');
        self::assertSame('Lydia and Farengar shared a meal.',
            BglTalkActions::run($offers['share_a_meal'], 'share_a_meal', null, 'They talked.', 'play', 5000, self::FIRST, self::SECOND, 'Dragonsreach', 7, $host));
        self::assertNull(BglTalkActions::run($offers['share_a_meal'], 'share_a_meal', 'refuse', 'They talked.', 'play', 5000, self::FIRST, self::SECOND, null, null, $host),
            'a refusal means nothing happens');
    }

    public function testWithoutPluginsNothingIsOffered(): void
    {
        self::assertSame([], BglTalkActions::offers('play', 5000, self::FIRST, self::SECOND, null, null, $this->host(['alpha'])));
    }

    public function testTheAnswerNamesOnlyOfferedActions(): void
    {
        $talk = static fn (string $action): string => '{"lines": [{"speaker": "Lydia", "text": "Come, sit."}, {"speaker": "Farengar", "text": "Gladly."}], '
            . '"summary": "They agreed to dine.", "action": ' . $action . '}';

        $named = BglConversation::parse($talk('{"name": "share_a_meal", "reason": "They agreed."}'), 'Lydia', 'Farengar', ['share_a_meal']);
        self::assertSame(['name' => 'share_a_meal', 'reason' => 'They agreed.'], $named['action']);
        self::assertSame(['name' => 'share_a_meal', 'reason' => null], BglConversation::parse($talk('{"name": "share_a_meal"}'), 'Lydia', 'Farengar', ['share_a_meal'])['action']);
        self::assertNull(BglConversation::parse($talk('{"name": "rob_a_bank"}'), 'Lydia', 'Farengar', ['share_a_meal'])['action'], 'not offered');
        self::assertNull(BglConversation::parse($talk('{"name": "share_a_meal"}'), 'Lydia', 'Farengar')['action'], 'nothing offered');
        self::assertNull(BglConversation::parse($talk('"share_a_meal"'), 'Lydia', 'Farengar', ['share_a_meal'])['action'], 'a bare string is not an action');
    }

    public function testWhatHappenedEndsTheSummaryAndTheEventText(): void
    {
        $result = BglConversation::parse('{"lines": [{"speaker": "Lydia", "text": "Come, sit."}, {"speaker": "Farengar", "text": "Gladly."}], "summary": "They agreed to dine."}',
            'Lydia', 'Farengar');
        $done = BglConversation::withAction($result, 'share_a_meal', 'Lydia and Farengar shared a meal.');

        self::assertSame('They agreed to dine. Lydia and Farengar shared a meal.', $done['summary']);
        self::assertStringEndsWith('Gladly." Lydia and Farengar shared a meal.', BglConversation::eventText('Lydia', 'Farengar', 'Dragonsreach', $done));
        self::assertStringEndsWith('Gladly."', BglConversation::eventText('Lydia', 'Farengar', 'Dragonsreach', $result));
    }

    /**
     * @param list<string> $ids
     */
    private function host(array $ids): PluginHost
    {
        $reader = new ManifestReader();
        PluginRegistry::build(array_map(static fn (string $id) => $reader->read(self::FIXTURES . '/' . $id), $ids), [], self::FIXTURES)->writeTo($this->registryFile);

        return new PluginHost(PluginRegistry::load($this->registryFile), self::FIXTURES, new class implements PluginFailures {
            public function record(string $id, string $error): bool
            {
                throw new \RuntimeException("Plugin {$id} failed: {$error}");
            }
        });
    }
}
