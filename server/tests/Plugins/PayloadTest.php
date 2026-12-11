<?php

declare(strict_types=1);

namespace Chevo\Tests\Plugins;

use Chevo\Managers\PluginManager\Api\Payload\ContextSectionsPayload;
use Chevo\Managers\PluginManager\Api\Payload\DialogueReplyPayload;
use Chevo\Managers\PluginManager\Api\Payload\PromptMessagesPayload;
use Chevo\Managers\PluginManager\Api\Payload\ResponseSchemaPayload;
use Chevo\Managers\PluginManager\Api\Payload\TtsTextPayload;
use InvalidArgumentException;
use PHPUnit\Framework\TestCase;

/**
 * Checks that hook values refuse changes that would break chevo.
 */
final class PayloadTest extends TestCase
{
    public function testPluginSectionsAreCheckedAndReplacedByName(): void
    {
        $payload = new ContextSectionsPayload('p', 1, 10, null, ['world' => []]);
        $payload = $payload->withPluginSection('notes', ['one'])->withPluginSection('notes', ['two'], 'world');

        self::assertSame([['name' => 'notes', 'after' => 'world', 'lines' => ['two']]], $payload->pluginSections());
        self::assertSame([], $payload->withPluginSection('notes', [])->pluginSections());
        self::assertSame('inventory', $payload->withPluginSection('notes', ['x'], 'inventory')->pluginSections()[0]['after']);
        $this->assertRefused(static fn () => $payload->withPluginSection('world', ['x']));
        $this->assertRefused(static fn () => $payload->withPluginSection('Bad Name', ['x']));
        $this->assertRefused(static fn () => $payload->withPluginSection('notes', ['x'], 'history'));
        $this->assertRefused(static fn () => $payload->withPluginSection('notes', array_fill(0, 51, 'x')));
        $this->assertRefused(static fn () => $payload->withSection('plugins', []));
    }

    public function testForcedReplyFieldsAreCheckedAndTheLastCallWins(): void
    {
        // A new emotion without an intensity drops the earlier intensity; the listener is a character id.
        $payload = (new ContextSectionsPayload('p', 1, 10, null, []))
            ->withForcedEmotion('sexy', 'strong')
            ->withForcedListener(12)
            ->withForcedEmotion('drunk');

        self::assertSame(['emotion' => 'drunk', 'listener_character_id' => 12], $payload->forcedReplyFields());
        self::assertSame($payload->forcedReplyFields(), $payload->withSection('world', [])->forcedReplyFields(), 'other changes keep them');
        self::assertSame(['listener_character_id' => ContextSectionsPayload::PLAYER],
            (new ContextSectionsPayload('p', 1, 10, null, []))->withForcedListener(ContextSectionsPayload::PLAYER)->forcedReplyFields());
        $this->assertRefused(static fn () => $payload->withForcedEmotion('Very Happy'));
        $this->assertRefused(static fn () => $payload->withForcedEmotion('happy', 'STRONG'));
        $this->assertRefused(static fn () => $payload->withForcedListener(-1));
    }

    public function testOtherValuesRefuseBrokenChanges(): void
    {
        $this->assertRefused(static fn () => (new ResponseSchemaPayload())->withField('message', 'mine'));
        $this->assertRefused(static fn () => (new ResponseSchemaPayload())->withField('note', ''));
        $this->assertRefused(static fn () => (new DialogueReplyPayload('r', ['message' => 'Hi']))->withMessage(' '));
        $this->assertRefused(static fn () => (new PromptMessagesPayload('r', []))->withMessages([['role' => 'tool', 'content' => 'x']]));
        $this->assertRefused(static fn () => (new TtsTextPayload('Hi', 'v', null, 'pockettts'))->withText(''));
    }

    /**
     * Checks that an action is refused.
     */
    private function assertRefused(callable $action): void
    {
        try {
            $action();
            self::fail('The change should have been refused.');
        } catch (InvalidArgumentException) {
            self::assertTrue(true);
        }
    }
}
