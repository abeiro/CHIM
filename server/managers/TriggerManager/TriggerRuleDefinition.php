<?php

/**
 * Checks and normalises one trigger rule as the editor receives it.
 *
 * Every field has a fixed type and range; anything else is refused with a
 * message the editor can show. The result is the row TriggerDAO stores and
 * the engine reads. README.md in this folder describes the format.
 */
declare(strict_types=1);

namespace Chevo\Managers\TriggerManager;

use Chevo\Managers\ContextManager\ContextEventType;
use InvalidArgumentException;

final class TriggerRuleDefinition
{
    // The quiet-moment trigger the game reports for the automatic director (DirectorMoments).
    public const IDLE = 'idle';

    public const NARRATOR_LINE = 'narrator_line';
    public const NPC_COMMENT = 'npc_comment';
    public const SCENE = 'scene';
    public const NPC_TASK = 'npc_task';
    public const ACTIONS = [self::NARRATOR_LINE, self::NPC_COMMENT, self::SCENE, self::NPC_TASK];
    // Actions that become speech and wait for a narrator trigger or a director moment.
    public const SPEECH_ACTIONS = [self::NARRATOR_LINE, self::NPC_COMMENT, self::SCENE];

    public const COOLDOWN_SCOPES = ['rule', 'npc', 'location'];
    public const OPERATORS = ['eq', 'ne', 'contains', 'in', 'gt', 'lt', 'exists'];

    public const MAX_RULES = 200;
    public const MAX_CONDITIONS = 8;
    public const MAX_IN_VALUES = 20;
    public const MAX_TEXT = 1000;
    public const MAX_VALUE_TEXT = 200;
    // NpcTaskDAO::TEXT_MAX_LENGTH.
    public const MAX_TASK_TEXT = 500;

    // Event types a rule may watch: what the game records, not the server's own bookkeeping or quest text.
    private const EVENT_TRIGGERS = [
        ContextEventType::Dialogue,
        ContextEventType::AmbientDialogue,
        ContextEventType::MenuDialogue,
        ContextEventType::Location,
        ContextEventType::NpcAction,
        ContextEventType::PlayerAction,
        ContextEventType::BookRead,
        ContextEventType::TimeSkip,
    ];

    private const DEFAULTS = [
        'enabled' => true,
        'conditions' => [],
        'npc_character_id' => null,
        'location_text' => null,
        'hour_from' => null,
        'hour_to' => null,
        'chance' => 100,
        'cooldown_seconds' => 600,
        'cooldown_scope' => 'rule',
        'priority' => 0,
        'wait_seconds' => 120,
    ];

    private const FIELDS = [
        'name', 'enabled', 'trigger', 'conditions', 'npc_character_id', 'location_text', 'hour_from', 'hour_to', 'chance',
        'cooldown_seconds', 'cooldown_scope', 'priority', 'action', 'action_text', 'wait_seconds',
    ];

    /**
     * The trigger names a rule may use, for the editor's list.
     *
     * @return list<string>
     */
    public static function triggers(): array
    {
        return array_merge([self::IDLE], array_map(static fn (ContextEventType $type): string => $type->value, self::EVENT_TRIGGERS));
    }

    /**
     * Whether a trigger name is one a rule may use: a listed event type, idle, or a plugin event type.
     */
    public static function isTrigger(string $trigger): bool
    {
        return in_array($trigger, self::triggers(), true)
            || preg_match('/^plugin\.[a-z0-9][a-z0-9_-]{0,63}\.[a-z][a-z0-9_]{0,63}$/', $trigger) === 1;
    }

    /**
     * Returns the checked rule, or throws with a message for the editor.
     *
     * Missing optional fields take their defaults. A field this format does
     * not have is refused, so a typo is never silently ignored.
     *
     * @param array<string, mixed> $input
     * @return array<string, mixed>
     * @throws InvalidArgumentException
     */
    public static function normalize(array $input): array
    {
        foreach (array_keys($input) as $key) {
            if (!in_array($key, self::FIELDS, true)) {
                throw new InvalidArgumentException("A rule has no field \"{$key}\".");
            }
        }
        $input += self::DEFAULTS;

        $rule = [];
        $rule['name'] = self::line($input['name'] ?? null, 120, 'The name');
        if (!is_bool($input['enabled'])) {
            throw new InvalidArgumentException('Enabled must be true or false.');
        }
        $rule['enabled'] = $input['enabled'];
        $trigger = $input['trigger'] ?? null;
        if (!is_string($trigger) || !self::isTrigger($trigger)) {
            throw new InvalidArgumentException('Choose a trigger from the list.');
        }
        $rule['trigger'] = $trigger;
        $rule['conditions'] = self::conditions($input['conditions']);
        $rule['npc_character_id'] = self::optionalInt($input['npc_character_id'], 1, 2147483647, 'The NPC');
        $rule['location_text'] = $input['location_text'] === null || $input['location_text'] === ''
            ? null : self::line($input['location_text'], 120, 'The location');
        $from = self::optionalInt($input['hour_from'], 0, 23, 'The first hour');
        $to = self::optionalInt($input['hour_to'], 0, 23, 'The last hour');
        if (($from === null) !== ($to === null)) {
            throw new InvalidArgumentException('Give both hours of the time window, or neither.');
        }
        $rule['hour_from'] = $from;
        $rule['hour_to'] = $to;
        $rule['chance'] = self::int($input['chance'], 1, 100, 'The chance');
        $rule['cooldown_seconds'] = self::int($input['cooldown_seconds'], 0, 604800, 'The cooldown');
        if (!in_array($input['cooldown_scope'], self::COOLDOWN_SCOPES, true)) {
            throw new InvalidArgumentException('The cooldown applies per rule, per NPC or per location.');
        }
        $rule['cooldown_scope'] = $input['cooldown_scope'];
        $rule['priority'] = self::int($input['priority'], -100, 100, 'The priority');
        $action = $input['action'] ?? null;
        if (!in_array($action, self::ACTIONS, true)) {
            throw new InvalidArgumentException('Choose an action from the list.');
        }
        $rule['action'] = $action;
        $rule['action_text'] = self::line($input['action_text'] ?? null, self::MAX_TEXT, 'The action text');
        $rule['wait_seconds'] = self::int($input['wait_seconds'], 10, 600, 'The wait time');
        if ($action === self::NPC_TASK && $rule['npc_character_id'] === null) {
            throw new InvalidArgumentException('A task rule names the NPC who gets the task.');
        }
        if ($action === self::NPC_TASK && mb_strlen($rule['action_text']) > self::MAX_TASK_TEXT) {
            throw new InvalidArgumentException('A task text is at most ' . self::MAX_TASK_TEXT . ' characters.');
        }
        if ($action === self::NPC_TASK && $trigger === self::IDLE) {
            throw new InvalidArgumentException('A task rule reacts to a game event, not to a quiet moment.');
        }
        if ($action === self::NARRATOR_LINE && $trigger === self::IDLE) {
            throw new InvalidArgumentException('A narrator rule reacts to a game event; the narrator\'s own triggers cover quiet moments.');
        }

        return $rule;
    }

    /**
     * Checks the condition list.
     *
     * @return list<array{path: string, op: string, value?: mixed}>
     */
    private static function conditions(mixed $conditions): array
    {
        if (!is_array($conditions) || !array_is_list($conditions) || count($conditions) > self::MAX_CONDITIONS) {
            throw new InvalidArgumentException('A rule has at most ' . self::MAX_CONDITIONS . ' conditions.');
        }
        $checked = [];
        foreach ($conditions as $condition) {
            if (!is_array($condition) || array_diff(array_keys($condition), ['path', 'op', 'value']) !== []) {
                throw new InvalidArgumentException('Each condition has a path, an operator and a value.');
            }
            $path = $condition['path'] ?? null;
            if (!is_string($path) || preg_match('/^[A-Za-z0-9_]{1,64}(\.[A-Za-z0-9_]{1,64}){0,5}$/', $path) !== 1) {
                throw new InvalidArgumentException('A condition path is a dotted field name such as action or item.name.');
            }
            $op = $condition['op'] ?? null;
            if (!in_array($op, self::OPERATORS, true)) {
                throw new InvalidArgumentException('Choose a condition operator from the list.');
            }
            if ($op === 'exists') {
                $checked[] = ['path' => $path, 'op' => $op];
                continue;
            }
            $value = $condition['value'] ?? null;
            if ($op === 'in') {
                if (!is_array($value) || !array_is_list($value) || $value === [] || count($value) > self::MAX_IN_VALUES) {
                    throw new InvalidArgumentException('An "in" condition lists 1 to ' . self::MAX_IN_VALUES . ' values.');
                }
                $value = array_map(self::scalar(...), $value);
            } elseif ($op === 'gt' || $op === 'lt') {
                if (!is_int($value) && !is_float($value)) {
                    throw new InvalidArgumentException('A "gt" or "lt" condition compares with a number.');
                }
            } else {
                $value = self::scalar($value);
            }
            $checked[] = ['path' => $path, 'op' => $op, 'value' => $value];
        }

        return $checked;
    }

    /**
     * A condition value: a short text line, a number or a boolean.
     */
    private static function scalar(mixed $value): string|int|float|bool
    {
        if (is_int($value) || is_float($value) || is_bool($value)) {
            return $value;
        }

        return self::line($value, self::MAX_VALUE_TEXT, 'A condition value');
    }

    /**
     * One line of text: trimmed, runs of white space made one space, no control characters.
     */
    private static function line(mixed $text, int $max, string $label): string
    {
        if (!is_string($text)) {
            throw new InvalidArgumentException("{$label} is required.");
        }
        $line = trim((string) preg_replace('/\s+/u', ' ', $text));
        if ($line === '' || mb_strlen($line) > $max || preg_match('/\p{Cc}/u', $line) === 1 || !mb_check_encoding($line, 'UTF-8')) {
            throw new InvalidArgumentException("{$label} must be 1 to {$max} characters on one line.");
        }

        return $line;
    }

    /**
     * A whole number in range.
     */
    private static function int(mixed $value, int $min, int $max, string $label): int
    {
        if (!is_int($value) || $value < $min || $value > $max) {
            throw new InvalidArgumentException("{$label} must be a whole number from {$min} to {$max}.");
        }

        return $value;
    }

    /**
     * A whole number in range, or null.
     */
    private static function optionalInt(mixed $value, int $min, int $max, string $label): ?int
    {
        return $value === null ? null : self::int($value, $min, $max, $label);
    }
}
