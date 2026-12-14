<?php

/**
 * Actions modders add without PHP: offered on a dialogue turn and run in game by their own Papyrus script.
 *
 * An imported action comes from a CSV file (its definition in core_action_custom, owner import_<source>) or from
 * the "content.actions" file of an enabled CHIM 4 plugin (owner = the plugin id). The mod's values are the
 * defaults; the user's edits live in core_action_custom under the same owner and wire name (for a CSV action, in
 * the same row as its definition), and its offer rules in that row's policy. When the NPC chooses one, the server sends plugin.action to the game, which
 * asks the player first when the action's confirmation is "ask", then calls <script>.OnChimAction. The
 * script answers with CHIM_API.CompleteRequest, and the result reaches the NPC's next prompt through
 * NpcActionOutcomes. The target and item the model chose travel in args_json; akTarget stays None.
 */
declare(strict_types=1);

namespace Chim\Managers\ActionsManager;

use Chim\Core\DbManager\Dao\ActionImportDAO;
use Chim\Lib\Logger;
use Chim\Managers\PluginManager\GameBridge;
use Chim\Managers\PluginManager\PluginManager;
use LogicException;
use Throwable;

final class ImportedActions
{
    /** The owner prefix of a CSV source. A plugin id never holds an underscore, so the two cannot meet. */
    public const OWNER_PREFIX = 'import_';

    /** The reply field each argument fills, as for plugin actions. */
    public const REPLY_FIELDS = ['target' => 'action_target', 'item' => 'action_item'];

    /** The longest argument value sent to the game, in bytes. */
    private const MAX_ARGUMENT_BYTES = 200;

    /**
     * Every imported action, read once per process: null until the first read.
     *
     * @var list<array<string, mixed>>|null
     */
    private static ?array $actions = null;

    /**
     * Returns every imported action with the mod's values, CSV sources first, ordered by owner and id.
     *
     * Each entry: owner, id, origin (game_file, upload or plugin), import_version, label, summary, description,
     * return_message, category, available_to, script, params (argument => instruction), confirmation (none or
     * ask), rules, enabled. A read that fails offers none of them.
     *
     * @return list<array<string, mixed>>
     */
    public static function all(): array
    {
        if (self::$actions !== null) {
            return self::$actions;
        }
        $actions = [];
        try {
            foreach (ActionImportDAO::readAll() as $row) {
                $actions[] = ['owner' => $row['owner'], 'id' => $row['id'], 'origin' => $row['origin'],
                    'import_version' => $row['import_version']] + $row['definition'];
            }
        } catch (LogicException) {
            // The database is not booted yet: nothing is remembered, so a later read after boot still sees the rows.
            return [];
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'ImportedActions', 'Imported actions could not be read (' . $exception::class . ').');
            $actions = [];
        }
        try {
            foreach (PluginManager::createDefault()->loadRegistry()->contentActions() as $owner => $definitions) {
                foreach ($definitions as $definition) {
                    $actions[] = ['owner' => (string) $owner, 'origin' => 'plugin'] + $definition;
                }
            }
        } catch (Throwable $exception) {
            Logger::log(Logger::INFO, 'ImportedActions', 'Plugin content actions could not be read (' . $exception::class . ').');
        }
        // A wire name belongs to its first owner; the import checks already refuse a second one.
        $byName = [];
        foreach ($actions as $action) {
            // The available_to column is one of the mod's offer rules; a rules cell that names it wins.
            $audience = is_array($action['available_to'] ?? null) ? $action['available_to'] : ActionEligibility::AUDIENCES;
            $action['rules'] = is_array($action['rules'] ?? null) ? $action['rules'] : [];
            if (!isset($action['rules']['available_to']) && array_diff(ActionEligibility::AUDIENCES, $audience) !== []) {
                $action['rules']['available_to'] = array_values($audience);
            }
            $byName[$action['id']] ??= $action;
        }
        self::$actions = array_values($byName);

        return self::$actions;
    }

    /**
     * Returns one imported action by wire name, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function find(string $id): ?array
    {
        foreach (self::all() as $action) {
            if ($action['id'] === $id) {
                return $action;
            }
        }

        return null;
    }

    /**
     * Forgets the read, after an import or a delete, and between tests.
     */
    public static function forget(): void
    {
        self::$actions = null;
    }

    /**
     * Returns the prompt rows of the imported actions that are enabled, with the user's text.
     *
     * Who is offered each one, when and where is decided afterwards by ActionEligibility, with the other rows.
     *
     * @return list<array{name: string, description: string, summary: string, arguments: array<string, string>}>
     */
    public static function offeredRows(): array
    {
        $rows = [];
        foreach (self::all() as $action) {
            $effective = ActionMetadata::effective($action['owner'], $action['id']);
            if ($effective === null || $effective['blocked']) {
                continue;
            }
            $rows[] = [
                'name' => $action['id'],
                'description' => (string) $effective['values']['description'],
                'summary' => (string) $effective['values']['summary'],
                'arguments' => $action['params'],
            ];
        }

        return $rows;
    }

    /**
     * Sends the imported action the NPC chose to its game script; returns the request id, or null when it did not go.
     *
     * The arguments are the reply's target and item for the arguments the action declares. A disabled action,
     * a missing game or an unknown NPC only logs: the spoken line still goes out.
     *
     * @param array<string, mixed> $reply The reconciled reply data.
     */
    public static function run(string $id, array $reply, int $actorCharacterId): ?string
    {
        $action = self::find($id);
        $effective = $action === null ? null : ActionMetadata::effective($action['owner'], $id);
        if ($action === null || $effective === null || $effective['blocked']) {
            return null;
        }
        $arguments = [];
        foreach (array_keys($action['params']) as $argument) {
            $value = $reply[self::REPLY_FIELDS[$argument] ?? ''] ?? null;
            if (is_string($value) && trim($value) !== '' && strlen(trim($value)) <= self::MAX_ARGUMENT_BYTES) {
                $arguments[$argument] = trim($value);
            }
        }
        $declaration = [
            'cooldown_seconds' => 0,
            'available_to' => $action['available_to'],
            'confirmation' => $effective['values']['confirmation'] === ActionMetadata::CONFIRM_ASK ? 'prisma_action' : 'none',
            'script' => $action['script'],
        ];
        try {
            $requestId = (new GameBridge())->runAction($action['owner'], $id, $declaration, $actorCharacterId, null, 0.0, $arguments, 'dialogue');
            Logger::log(Logger::INFO, 'ImportedActions', "Imported action '{$id}' sent to the game as {$requestId}.");

            return $requestId;
        } catch (Throwable $exception) {
            Logger::log(Logger::INFO, 'ImportedActions', "Imported action '{$id}' did not reach the game: " . $exception->getMessage());

            return null;
        }
    }
}
