<?php

/**
 * Tests trigger rule checking and condition matching, without a database.
 */
declare(strict_types=1);

namespace Chevo\Tests\TriggerManager;

use Chevo\Managers\TriggerManager\TriggerConditions;
use Chevo\Managers\TriggerManager\TriggerRuleDefinition;
use InvalidArgumentException;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

final class TriggerRuleDefinitionTest extends TestCase
{
    /**
     * A minimal rule takes the defaults; conditions are kept in order.
     */
    public function testMinimalRuleTakesDefaults(): void
    {
        $rule = TriggerRuleDefinition::normalize([
            'name' => 'Dragon talk',
            'trigger' => 'location',
            'action' => 'narrator_line',
            'action_text' => 'Remark on the old dragon mound.',
            'conditions' => [['path' => 'name', 'op' => 'contains', 'value' => 'Mound'], ['path' => 'cleared', 'op' => 'exists']],
        ]);

        $this->assertTrue($rule['enabled']);
        $this->assertSame(100, $rule['chance']);
        $this->assertSame(600, $rule['cooldown_seconds']);
        $this->assertSame('rule', $rule['cooldown_scope']);
        $this->assertSame(120, $rule['wait_seconds']);
        $this->assertNull($rule['npc_character_id']);
        $this->assertSame([['path' => 'name', 'op' => 'contains', 'value' => 'Mound'], ['path' => 'cleared', 'op' => 'exists']], $rule['conditions']);
    }

    /**
     * Unknown fields, unknown triggers and the action rules are refused with a message for the editor.
     *
     * @param array<string, mixed> $change
     */
    #[DataProvider('refusedRules')]
    public function testRefusesInvalidRules(array $change, string $message): void
    {
        $this->expectException(InvalidArgumentException::class);
        $this->expectExceptionMessage($message);
        TriggerRuleDefinition::normalize($change + ['name' => 'Rule', 'trigger' => 'location', 'action' => 'npc_comment', 'action_text' => 'Say hello.']);
    }

    /**
     * @return array<string, array{array<string, mixed>, string}>
     */
    public static function refusedRules(): array
    {
        return [
            'unknown field' => [['secret' => 1], 'no field "secret"'],
            'unknown trigger' => [['trigger' => 'quest.stage'], 'Choose a trigger'],
            'task without npc' => [['action' => 'npc_task'], 'names the NPC'],
            'task on idle' => [['action' => 'npc_task', 'trigger' => 'idle', 'npc_character_id' => 4], 'not to a quiet moment'],
            'narrator on idle' => [['action' => 'narrator_line', 'trigger' => 'idle'], 'narrator\'s own triggers'],
            'half hour window' => [['hour_from' => 20], 'both hours'],
            'chance zero' => [['chance' => 0], 'chance'],
            'bad operator' => [['conditions' => [['path' => 'name', 'op' => 'like', 'value' => 'x']]], 'operator'],
            'too many in values' => [['conditions' => [['path' => 'name', 'op' => 'in', 'value' => range(1, 21)]]], '"in" condition'],
            'text compared as number' => [['conditions' => [['path' => 'gold', 'op' => 'gt', 'value' => 'lots']]], 'number'],
        ];
    }

    /**
     * Plugin events are accepted by name; the server's own bookkeeping events are not.
     */
    public function testPluginTriggersAreAccepted(): void
    {
        $this->assertTrue(TriggerRuleDefinition::isTrigger('plugin.weather.storm'));
        $this->assertTrue(TriggerRuleDefinition::isTrigger('idle'));
        $this->assertFalse(TriggerRuleDefinition::isTrigger('plugin.'));
        $this->assertFalse(TriggerRuleDefinition::isTrigger('quest.stage'));
    }

    /**
     * Scope, location, a window past midnight and payload conditions all have to hold.
     */
    public function testConditionsMatch(): void
    {
        $rule = TriggerRuleDefinition::normalize([
            'name' => 'Night guard',
            'trigger' => 'npc.action',
            'action' => 'npc_comment',
            'action_text' => 'Grumble about the night shift.',
            'npc_character_id' => 7,
            'location_text' => 'whiterun',
            'hour_from' => 22,
            'hour_to' => 3,
            'conditions' => [
                ['path' => 'action', 'op' => 'in', 'value' => ['patrol', 'Guard']],
                ['path' => 'target.gold', 'op' => 'gt', 'value' => 10],
            ],
        ]);
        $payload = ['action' => 'GUARD', 'target' => ['gold' => '25']];

        $this->assertTrue(TriggerConditions::matches($rule, $payload, [3, 7], 'Whiterun Gate', 23));
        $this->assertTrue(TriggerConditions::matches($rule, $payload, [7], 'Whiterun Gate', 2));
        $this->assertFalse(TriggerConditions::matches($rule, $payload, [7], 'Whiterun Gate', 12), 'outside the window');
        $this->assertFalse(TriggerConditions::matches($rule, $payload, [3], 'Whiterun Gate', 23), 'another NPC');
        $this->assertFalse(TriggerConditions::matches($rule, $payload, [7], 'Riverwood', 23), 'another place');
        $this->assertFalse(TriggerConditions::matches($rule, $payload, [7], null, 23), 'no place known');
        $this->assertFalse(TriggerConditions::matches($rule, ['action' => 'guard', 'target' => ['gold' => 5]], [7], 'Whiterun', 23), 'too little gold');
        $this->assertFalse(TriggerConditions::matches($rule, ['action' => 'sleep', 'target' => ['gold' => 50]], [7], 'Whiterun', 23), 'another action');
    }
}
