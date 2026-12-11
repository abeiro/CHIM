<?php

/**
 * Cheat Mode console command: on a Cheat Mode line the answering NPC may have the game run one console command.
 *
 * The chat's Cheat Mode marks a direct player line with dialogue.compliance "obey". When the game also sends the
 * integer request flag cheat_console on that same line, the prompt lists run_console_command and the reply schema
 * gains console_command, one Skyrim console command the model writes. A reply that names the action and a command
 * that passes acceptCommand() publishes dialogue.action run_console_command with result.console_command. The game
 * accepts it only for the exact line it offered it on, once, and shows the exact command to the player first: it
 * runs only after the player chooses Run. Cancel, a new line or no answer runs nothing and asks for no reply. When
 * the line carried action_receipts the action is marked, and the player's answer comes back as an action receipt
 * (ActionReceipt), which the next turn shows in <action_outcomes>.
 *
 * It is never offered without dialogue.compliance "obey", on a Rechat continuation, a scene, an observation or any
 * other input mode. A few commands that end or wreck the session are refused here and again by the game: quitting,
 * batch files, saving or loading, and the menu and collision toggles. Everything else is allowed by design, behind the
 * player's confirmation in the game. The command text is logged where it is published and where it is run.
 */
declare(strict_types=1);

namespace Chim\Managers\ActionsManager;

use Chim\Managers\ContextManager\PlayerLineDelivery;

final class CheatConsoleAction
{
    /** The action name and the dialogue.action value the game reads. */
    public const ACTION = 'run_console_command';

    /** The request flag, held outside the request body before plugins run. Integer 1 only. */
    public const CAPABILITY = 'cheat_console';

    /** The reply field the model writes the command in, and the dialogue.action result field. */
    public const REPLY_FIELD = 'console_command';
    public const RESULT_FIELD = 'console_command';

    /** The most characters a command may have. */
    public const MAX_LENGTH = 200;

    /**
     * Console verbs that are never run, lower case. They quit the game, run batch files, save or load, or toggle the
     * menus or collision. The game refuses the same list.
     */
    public const BLOCKED_VERBS = [
        'qqq', 'quitgame', 'bat', 'runbatchscript', 'save', 'load', 'saveini', 'reloadallini',
        'tm', 'togglemenus', 'tcl', 'togglecollision',
    ];

    /** What the reply schema says about console_command. */
    public const REPLY_INSTRUCTION = 'Only when action is ' . self::ACTION . ': exactly one Skyrim console command that does'
        . ' what was asked, naming its reference explicitly, for example player.additem f 1000 or set gamehour to 22.'
        . ' Otherwise an empty string.';

    /** The prompt's action row. */
    private const ROW = [
        'name' => self::ACTION,
        'summary' => 'Make anything the player asked happen through one Skyrim console command.',
        'description' => 'Make anything the player asked happen through one Skyrim console command, when no other'
            . ' action does it. Write the command in console_command. Name the reference explicitly: player. for the'
            . ' player, or a form ID. Examples: player.additem f 1000 (1000 gold), set gamehour to 22 (night),'
            . ' player.setav health 1000.',
    ];

    /**
     * Returns the action for the prompt.
     *
     * @return list<array<string, string>>
     */
    public static function actions(): array
    {
        return [self::ROW];
    }

    /**
     * Binds the original direct player line the same way a dialogue.action does.
     *
     * @param array<string, mixed> $input
     * @return array<string, mixed>|null
     */
    public static function origin(array $input): ?array
    {
        return DialogueActions::origin($input);
    }

    /**
     * Whether this request is a Cheat Mode line that may be offered the command: a direct player line
     * (input_mode standard or voice) carrying dialogue.compliance "obey".
     *
     * @param array<string, mixed> $input
     */
    public static function cheatLine(array $input): bool
    {
        $dialogue = $input['dialogue'] ?? null;
        if (($input['type'] ?? null) !== 'dialogue.request' || !is_array($dialogue)
            || ($dialogue[PlayerLineDelivery::COMPLIANCE_FIELD] ?? null) !== 'obey') {
            return false;
        }

        return in_array($dialogue['input_mode'] ?? null, ['standard', 'voice'], true);
    }

    /**
     * Returns the command to publish, or null when it may not be run.
     *
     * The command must be a consoleLine() and its verb, the first word after an optional "reference." prefix, must
     * not be in BLOCKED_VERBS.
     */
    public static function acceptCommand(mixed $value): ?string
    {
        $command = self::consoleLine($value);
        if ($command === null) {
            return null;
        }
        $verb = self::verb($command);
        if ($verb === '' || in_array($verb, self::BLOCKED_VERBS, true)) {
            return null;
        }

        return $command;
    }

    /**
     * Returns the trimmed command when it is one line of 1 to MAX_LENGTH characters, valid UTF-8 and free of control
     * characters, else null. Any verb passes: the distro assistant's console tool uses this check alone.
     */
    public static function consoleLine(mixed $value): ?string
    {
        if (!is_string($value) || !mb_check_encoding($value, 'UTF-8') || preg_match('/[\p{Cc}\p{Zl}\p{Zp}]/u', $value) === 1) {
            return null;
        }
        $command = trim($value);
        $length = mb_strlen($command, 'UTF-8');

        return $length === 0 || $length > self::MAX_LENGTH ? null : $command;
    }

    /**
     * The command's verb in lower case: its first word, without a leading "reference." prefix.
     */
    public static function verb(string $command): string
    {
        $first = strtolower(preg_split('/\s+/', trim($command), 2)[0] ?? '');
        $dot = strrpos($first, '.');
        if ($dot !== false) {
            $first = substr($first, $dot + 1);
        }

        return $first;
    }

    /**
     * Receipt shape (ActionDefinitions): exactly one console_command that acceptCommand() lets through unchanged.
     *
     * @param array<string, mixed> $fields
     */
    public static function coversReceipt(array $fields, string $action): bool
    {
        $command = $fields[self::RESULT_FIELD] ?? null;

        return $action === self::ACTION && count($fields) === 1 && is_string($command) && self::acceptCommand($command) === $command;
    }

    /**
     * Builds the dialogue.action fields.
     *
     * @return array{console_command: string}
     */
    public static function result(string $command): array
    {
        return [self::RESULT_FIELD => $command];
    }
}
