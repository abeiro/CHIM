<?php

/** Translate a confirmed commitment into the same revision-checked writes as the editor. */
declare(strict_types=1);

namespace Chim\Managers\ActionsManager;

use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\ScheduleManager\ScheduleManager;

final class ScheduleAction
{
    public const ACTIONS = ScheduleManager::ACTIONS;

    /** Bind the schedule flag before any plugin can change the speaker. */
    public static function origin(array $input): ?array {
        return DialogueActions::origin($input);
    }

    /** Keep the resolver choices separate so each action has its own turn gate. */
    public static function definitions(): array {
        $definitions = [];
        foreach (self::ACTIONS as $name => $summary) {
            $first = $name === 'create_schedule';
            $definitions[] = new ActionDefinition(
                family: $name, label: ucfirst(str_replace('_', ' ', $name)), owner: self::class,
                rows: static fn (): array => [['name' => $name, 'summary' => $summary, 'description' => $summary]],
                scopes: ['npc'], requestFlag: $first ? 'npc_schedules' : null,
                binding: $first ? ActionDefinition::BINDING_LINE : ActionDefinition::BINDING_CUSTOM,
                resolution: 'npc_task', receipt: [self::class, 'coversReceipt'], receiptField: $name,
                capability: $first ? 'npc_schedules' : null,
            );
        }
        return $definitions;
    }

    /** Ask for one compact argument on the existing dialogue reply, with no second free-form generation. */
    public const RULES = 'Use daily, once:today, once:tomorrow, once:YYYY-MM-DD, weekly:mon,wed,fri, monthly:1,15 '
        . 'or every:3:YYYY-MM-DD (every N days starting on that date). Substitute actual days and Skyrim dates. '
        . 'Use once for a single appointment. Omit RULE on edits to preserve frequency. ';

    public const INSTRUCTION = 'For an agreed schedule put in action_item new|stay|PLACE|HH:MM|MINUTES|PURPOSE|RULE '
        . '(replace with actual visit or stay, exact place, 24-hour time, minutes). Use a short activity name for PURPOSE, without times or place. '
        . 'To agree to meet the player use meet (wait for the player, once only) instead of visit or stay, '
        . 'with MINUTES the longest you will wait and a once RULE. '
        . self::RULES . 'For update_schedule replace new with the listed R number '
        . 'and include the full revised plan. For cancel_schedule or resume_schedule put only R1 or the matching R number. '
        . 'Never change locked routines. Ask if ambiguous.';

    /** Only a validated proposal travels with the task receipt. */
    public static function result(string $action, ?string $item, array $offer, string $play, int $npc, ConfigManager $config): ?array {
        $proposal = ScheduleManager::propose($action, $item, $offer, $play);
        if ($proposal === null) {
            return null;
        }
        $text = str_replace('_', ' ', $action) . ' ' . $proposal['fields']['name'];
        $task = NpcTaskAction::createResult($text)[NpcTaskAction::CREATE] ?? null;

        return !$task ? null : [$action => $task + ['notify' => $config->isOn(ConfigManager::SCHEDULE_NOTIFY, $npc),
            'proposal' => $proposal]];
    }

    /** Only the server-published proposal may be confirmed, never arguments supplied by a receipt. */
    public static function coversReceipt(array $fields, string $action): bool {
        $task = $fields[$action] ?? null;
        return count($fields) === 1 && is_array($task) && count($task) === 4 && is_bool($task['notify'] ?? null)
            && is_array($task['proposal']['fields'] ?? null)
            && NpcTaskAction::published('create_task', ['create_task' => ['task_id' => $task['task_id'] ?? null, 'text' => $task['text'] ?? null]]);
    }

    /** Called inside the first receipt transaction with the current playthrough and session locked. */
    public static function confirm(array $receipt, array $result): void {
        $action = $receipt['action'];
        if (!isset(self::ACTIONS[$action]) || $receipt['outcome'] !== 'applied' || $receipt['reason'] !== 'task_confirmed'
            || !self::coversReceipt([$action => $result[$action] ?? null], $action)) {
            return;
        }
        ScheduleManager::apply($receipt['playthrough_id'], $receipt['character_id'], $result[$action]['proposal'],
            'dialogue', new ConfigManager());
    }
}
