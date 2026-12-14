<?php

/**
 * Reads, previews, applies and exports CHIM 4 action CSV files, and checks plugin "content.actions" files.
 *
 * One file is one source: Data/CHIM/<source>_actions.csv in the game, or a file uploaded in the Actions tab
 * under a source name. Its actions are stored under owner import_<source>, and each wire name is
 * <source>_<id>. The columns are listed in COLUMNS and documented for modders in docs/plugins/actions-csv.md.
 * A file is applied whole or not at all: one problem refuses it. Applying a file inserts new actions,
 * replaces an action only when its import_version is higher than the stored one, and deletes the source's
 * actions the file no longer lists. The user's edits are never in the file and survive every re-import.
 */
declare(strict_types=1);

namespace Chim\Managers\ActionsManager;

use Chim\Core\DbManager\Dao\ActionImportDAO;
use Chim\Managers\PluginManager\PluginManager;
use InvalidArgumentException;
use JsonException;
use Throwable;

final class ActionImport
{
    /** Every column a file may have, in export order. The header names them; order and case do not matter. */
    public const COLUMNS = [
        'id', 'label', 'summary', 'description', 'return_message', 'category', 'available_to', 'script', 'params',
        'confirmation', 'rules', 'enabled', 'import_version',
    ];

    /** The columns every file must have. */
    public const REQUIRED = ['id', 'description', 'script'];

    public const MAX_BYTES = 262144;
    public const MAX_ROWS = 64;
    public const MAX_SOURCE_CHARS = 24;
    public const ORIGIN_GAME_FILE = 'game_file';
    public const ORIGIN_UPLOAD = 'upload';

    /** The instruction an argument gets when the file names it without one. */
    private const DEFAULT_INSTRUCTIONS = [
        'target' => 'Who or what the action is aimed at, named exactly as in the conversation; empty when none.',
        'item' => 'The item the action uses, named exactly as in the conversation; empty when none.',
    ];

    /**
     * Returns the source name a file name or a typed name stands for, or null when none can be made.
     *
     * "MyMod_actions.csv" and "mymod" both give "mymod". A name must start with a letter and hold only letters and
     * digits: any other character refuses it, so two different files never share one source.
     */
    public static function sourceOf(string $name): ?string
    {
        $base = strtolower(basename(str_replace('\\', '/', $name)));
        $source = preg_replace('/(_actions)?\.csv\z/', '', $base) ?? '';

        return preg_match('/\A[a-z][a-z0-9]{0,' . (self::MAX_SOURCE_CHARS - 1) . '}\z/', $source) === 1 ? $source : null;
    }

    /**
     * Checks a file and compares it with what is stored, without writing.
     *
     * The answer lists each action with status new, update (higher import_version), kept (same or lower
     * import_version: the stored values stay) and the stored ids the file no longer lists (removed). digest
     * binds the preview to the apply. problems refuse the whole file.
     *
     * @return array{source: string, owner: string, origin: string, actions: list<array<string, mixed>>, removed: list<string>, problems: list<string>, digest: string}
     * @throws InvalidArgumentException When the source name is not one a file can have.
     */
    public static function preview(string $sourceName, string $csv, string $origin): array
    {
        $source = self::sourceOf($sourceName) ?? throw new InvalidArgumentException(
            'The source name must hold 1 to ' . self::MAX_SOURCE_CHARS . ' letters or digits, starting with a letter.'
        );
        $owner = ImportedActions::OWNER_PREFIX . $source;
        $problems = [];
        $parsed = self::parse($source, $csv, $problems);
        $stored = [];
        foreach (ImportedActions::all() as $action) {
            if ($action['owner'] === $owner) {
                $stored[$action['id']] = $action['import_version'];
            }
        }
        $actions = [];
        foreach ($parsed as $row) {
            $version = $stored[$row['id']] ?? null;
            $actions[] = [
                'id' => $row['id'],
                'line' => $row['line'],
                'import_version' => $row['import_version'],
                'stored_version' => $version,
                'status' => $version === null ? 'new' : ($row['import_version'] > $version ? 'update' : 'kept'),
            ] + $row['definition'];
        }
        $removed = array_values(array_diff(array_keys($stored), array_column($parsed, 'id')));
        $preview = [
            'source' => $source,
            'owner' => $owner,
            'origin' => $origin,
            'actions' => $actions,
            'removed' => $removed,
            'problems' => $problems,
        ];
        $preview['digest'] = hash('sha256', json_encode($preview, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE));

        return $preview;
    }

    /**
     * Applies a checked file and returns what happened to each action.
     *
     * $digest, when given, must be the digest of the preview the user reviewed; a file that changed meanwhile,
     * or a store that changed under it, is refused so it can be previewed again.
     *
     * @return array{source: string, owner: string, added: list<string>, updated: list<string>, kept: list<string>, removed: list<string>}
     * @throws InvalidArgumentException When the file has problems or the digest no longer matches.
     */
    public static function apply(string $sourceName, string $csv, string $origin, ?string $digest = null): array
    {
        $preview = self::preview($sourceName, $csv, $origin);
        if ($preview['problems'] !== []) {
            throw new InvalidArgumentException('The file was not imported: ' . implode(' ', array_slice($preview['problems'], 0, 8)));
        }
        if ($digest !== null && !hash_equals($preview['digest'], $digest)) {
            throw new InvalidArgumentException('The file or the stored actions changed since the preview. Preview it again.');
        }
        $rows = [];
        foreach (self::parse($preview['source'], $csv, $problems) as $row) {
            $rows[] = ['id' => $row['id'], 'import_version' => $row['import_version'], 'definition' => $row['definition']];
        }
        $result = ActionImportDAO::replaceOwner($preview['owner'], $origin, $rows);
        ImportedActions::forget();
        ActionMetadata::beginRead();

        return ['source' => $preview['source'], 'owner' => $preview['owner']] + $result;
    }

    /**
     * Writes one source's actions as a CSV file in the import format, with the user's edits applied.
     *
     * The import_version is the stored one, so importing the export again changes nothing until it is raised.
     *
     * @throws InvalidArgumentException When the owner holds no imported action.
     */
    public static function export(string $owner): string
    {
        $handle = fopen('php://temp', 'r+');
        fputcsv($handle, self::COLUMNS, ',', '"', '');
        $prefix = substr($owner, strlen(ImportedActions::OWNER_PREFIX)) . '_';
        $count = 0;
        foreach (ImportedActions::all() as $action) {
            if ($action['owner'] !== $owner || $action['origin'] === 'plugin') {
                continue;
            }
            $values = ActionMetadata::effective($owner, $action['id'])['values'] ?? [];
            $params = [];
            foreach ($action['params'] as $name => $instruction) {
                $params[] = $instruction === self::DEFAULT_INSTRUCTIONS[$name] ? $name : $name . '=' . $instruction;
            }
            $rules = ActionEligibility::stored()['policies'][$action['id']] ?? [];
            fputcsv($handle, [
                str_starts_with($action['id'], $prefix) ? substr($action['id'], strlen($prefix)) : $action['id'],
                $values['label'] ?? $action['label'],
                $values['summary'] ?? $action['summary'],
                $values['description'] ?? $action['description'],
                $values['return_message'] ?? $action['return_message'],
                $values['category'] ?? $action['category'],
                implode('|', $action['available_to']),
                $action['script'],
                implode('|', $params),
                $values['confirmation'] ?? $action['confirmation'],
                $rules === [] ? '' : json_encode((object) $rules, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES),
                ($values['enabled'] ?? $action['enabled']) === true ? 'true' : 'false',
                (string) $action['import_version'],
            ], ',', '"', '');
            $count++;
        }
        if ($count === 0) {
            throw new InvalidArgumentException('No imported action belongs to ' . $owner . '.');
        }
        rewind($handle);
        $csv = (string) stream_get_contents($handle);
        fclose($handle);

        return $csv;
    }

    /**
     * Reads a plugin's "content.actions" file: {"actions": [{...}]}, each object holding the CSV columns as keys.
     *
     * Wire names are <plugin id with "-" as "_">_<id>. Problems are added to $problems with $where in front.
     *
     * @param list<string> $problems
     * @return list<array<string, mixed>> Each action's id, import_version and mod values, as ImportedActions lists them.
     */
    public static function readPluginFile(string $file, string $where, string $pluginId, array &$problems): array
    {
        $text = is_file($file) ? (string) file_get_contents($file, false, null, 0, self::MAX_BYTES + 1) : '';
        try {
            $data = json_decode($text, true, 8, JSON_THROW_ON_ERROR);
        } catch (JsonException) {
            $data = null;
        }
        $list = is_array($data) ? ($data['actions'] ?? null) : null;
        if (strlen($text) > self::MAX_BYTES || !is_array($list) || !array_is_list($list) || count($list) > self::MAX_ROWS) {
            $problems[] = "{$where} must hold {\"actions\": [...]} with at most " . self::MAX_ROWS . ' actions.';

            return [];
        }
        $prefix = str_replace('-', '_', $pluginId);
        $actions = [];
        $seen = [];
        foreach ($list as $index => $entry) {
            if (!is_array($entry) || array_is_list($entry)) {
                $problems[] = "{$where} action " . ($index + 1) . ' must be an object.';
                continue;
            }
            $values = [];
            foreach ($entry as $key => $value) {
                $values[strtolower((string) $key)] = is_array($value) ? json_encode($value, JSON_UNESCAPED_UNICODE) : (is_bool($value) ? ($value ? 'true' : 'false') : (string) $value);
            }
            $checked = self::checkRow($values, $prefix, $pluginId, "{$where} action " . ($index + 1), $problems, $seen);
            if ($checked !== null) {
                $actions[] = ['id' => $checked['id'], 'import_version' => $checked['import_version']] + $checked['definition'];
            }
        }

        return $actions;
    }

    /**
     * Splits the CSV text into checked rows. Problems are added to $problems; a refused row is left out.
     *
     * @param list<string> $problems
     * @return list<array{line: int, id: string, import_version: int, definition: array<string, mixed>}>
     */
    private static function parse(string $source, string $csv, ?array &$problems): array
    {
        $problems ??= [];
        if (strlen($csv) > self::MAX_BYTES) {
            $problems[] = 'The file is larger than 256 KiB.';

            return [];
        }
        if (!mb_check_encoding($csv, 'UTF-8')) {
            $problems[] = 'The file is not UTF-8 text.';

            return [];
        }
        $csv = preg_replace('/\A\xEF\xBB\xBF/', '', $csv) ?? $csv;
        $handle = fopen('php://temp', 'r+');
        fwrite($handle, $csv);
        rewind($handle);
        $header = fgetcsv($handle, null, ',', '"', '');
        if (!is_array($header) || $header === [null]) {
            fclose($handle);
            $problems[] = 'The file has no header line.';

            return [];
        }
        $columns = array_map(static fn (?string $name): string => strtolower(trim((string) $name)), $header);
        foreach (array_diff($columns, self::COLUMNS) as $unknown) {
            $problems[] = 'Unknown column "' . $unknown . '". The columns are: ' . implode(', ', self::COLUMNS) . '.';
        }
        foreach (array_diff(self::REQUIRED, $columns) as $missing) {
            $problems[] = 'The column "' . $missing . '" is required.';
        }
        if (count(array_unique($columns)) !== count($columns)) {
            $problems[] = 'A column is named twice.';
        }
        if ($problems !== []) {
            fclose($handle);

            return [];
        }
        $rows = [];
        $seen = [];
        $line = 1;
        while (($cells = fgetcsv($handle, null, ',', '"', '')) !== false) {
            $line++;
            if ($cells === [null] || implode('', array_map('strval', $cells)) === '') {
                continue;
            }
            if (count($rows) >= self::MAX_ROWS) {
                $problems[] = 'The file has more than ' . self::MAX_ROWS . ' actions.';
                break;
            }
            if (count($cells) !== count($columns)) {
                $problems[] = "Line {$line}: expected " . count($columns) . ' cells, found ' . count($cells) . '.';
                continue;
            }
            $owner = ImportedActions::OWNER_PREFIX . $source;
            $checked = self::checkRow(array_combine($columns, array_map('strval', $cells)), $source, $owner, "Line {$line}", $problems, $seen);
            if ($checked !== null) {
                $rows[] = ['line' => $line] + $checked;
            }
        }
        fclose($handle);
        if ($rows === [] && $problems === []) {
            $problems[] = 'The file lists no action.';
        }

        return $rows;
    }

    /**
     * Checks one action's cells and returns its wire name, import_version and mod values, or null.
     *
     * $prefix starts every wire name; $owner is who stores it (import_<source> or the plugin id).
     *
     * @param array<string, string> $cells Column => cell text.
     * @param list<string> $problems
     * @param array<string, true> $seen Wire names already listed in this file.
     * @return array{id: string, import_version: int, definition: array<string, mixed>}|null
     */
    private static function checkRow(array $cells, string $prefix, string $owner, string $where, array &$problems, array &$seen): ?array
    {
        $before = count($problems);
        $text = static fn (string $column): string => trim(preg_replace('/\s+/u', ' ', $cells[$column] ?? '') ?? '');
        $key = strtolower($text('id'));
        $id = str_starts_with($key, $prefix . '_') ? $key : $prefix . '_' . $key;
        if (preg_match('/\A[a-z][a-z0-9_]{0,40}\z/', $key) !== 1 || strlen($id) > 64) {
            $problems[] = "{$where}: id must be 1 to 41 lowercase letters, digits or underscores, starting with a letter.";
        } elseif (isset($seen[$id])) {
            $problems[] = "{$where}: id {$key} is listed twice.";
        } else {
            $seen[$id] = true;
            $taken = self::nameTakenBy($id, $owner);
            if ($taken !== null) {
                $problems[] = "{$where}: the action name {$id} is already used by {$taken}.";
            }
        }
        $description = $text('description');
        if (!self::plainText($description, 1, ActionMetadata::DESCRIPTION_MAX)) {
            $problems[] = "{$where}: description must be 1 to " . ActionMetadata::DESCRIPTION_MAX . ' characters.';
        }
        $label = $text('label') !== '' ? $text('label') : ucfirst(str_replace('_', ' ', $key));
        if (!self::plainText($label, 1, ActionMetadata::LABEL_MAX)) {
            $problems[] = "{$where}: label must be 1 to " . ActionMetadata::LABEL_MAX . ' characters.';
        }
        $summary = $text('summary') !== '' ? $text('summary')
            : mb_substr(DialogueActions::summaryOf(['description' => $description]), 0, ActionMetadata::SUMMARY_MAX, 'UTF-8');
        if (!self::plainText($summary, 1, ActionMetadata::SUMMARY_MAX)) {
            $problems[] = "{$where}: summary must be 1 to " . ActionMetadata::SUMMARY_MAX . ' characters.';
        }
        $returnMessage = $text('return_message');
        if ($returnMessage !== '' && !self::plainText($returnMessage, 1, ActionMetadata::RETURN_MESSAGE_MAX)) {
            $problems[] = "{$where}: return_message must be at most " . ActionMetadata::RETURN_MESSAGE_MAX . ' characters.';
        }
        $category = str_replace([' & ', ' and ', ' ', '&'], '_', strtolower($text('category')));
        $category = $category === '' ? 'custom' : $category;
        if (!in_array($category, ActionMetadata::CATEGORIES, true)) {
            $problems[] = "{$where}: category must be one of " . implode(', ', ActionMetadata::CATEGORIES) . '.';
        }
        $audience = $text('available_to') === '' ? ActionEligibility::AUDIENCES
            : array_values(array_unique(preg_split('/[\s,|]+/', strtolower($text('available_to')), -1, PREG_SPLIT_NO_EMPTY) ?: []));
        if ($audience === [] || array_diff($audience, ActionEligibility::AUDIENCES) !== []) {
            $problems[] = "{$where}: available_to must be npc, follower or both.";
        }
        $script = $text('script');
        if (preg_match('/\A[A-Za-z_][A-Za-z0-9_]{0,63}\z/', $script) !== 1) {
            $problems[] = "{$where}: script must be a Papyrus script name.";
        }
        $params = self::params($text('params'), $where, $problems);
        $confirmation = strtolower($text('confirmation')) === '' ? 'none' : strtolower($text('confirmation'));
        if (!in_array($confirmation, ['none', ActionMetadata::CONFIRM_ASK], true)) {
            $problems[] = "{$where}: confirmation must be none or ask.";
        }
        $rules = [];
        if (trim($cells['rules'] ?? '') !== '') {
            try {
                $rules = ActionEligibility::normalize($id, json_decode((string) $cells['rules'], true, 8, JSON_THROW_ON_ERROR), true, ActionEligibility::IMPORTED_FIELDS);
            } catch (JsonException) {
                $problems[] = "{$where}: rules must be a JSON object.";
            } catch (InvalidArgumentException $exception) {
                $problems[] = "{$where}: rules: " . $exception->getMessage();
            }
        }
        $enabled = self::flag($text('enabled'));
        if ($enabled === null) {
            $problems[] = "{$where}: enabled must be true or false.";
        }
        $version = $text('import_version') === '' ? '0' : $text('import_version');
        if (preg_match('/\A[0-9]{1,9}\z/', $version) !== 1) {
            $problems[] = "{$where}: import_version must be a whole number.";
        }
        if (count($problems) !== $before) {
            return null;
        }

        return [
            'id' => $id,
            'import_version' => (int) $version,
            'definition' => [
                'label' => $label,
                'summary' => $summary,
                'description' => $description,
                'return_message' => $returnMessage,
                'category' => $category,
                'available_to' => array_values(array_intersect(ActionEligibility::AUDIENCES, $audience)),
                'script' => $script,
                'params' => $params,
                'confirmation' => $confirmation,
                'rules' => $rules,
                'enabled' => $enabled,
            ],
        ];
    }

    /**
     * Reads the params cell: "target", "item", "target|item", each optionally "name=instruction".
     *
     * @param list<string> $problems
     * @return array<string, string> Argument => the instruction the resolver reads.
     */
    private static function params(string $cell, string $where, array &$problems): array
    {
        $params = [];
        foreach ($cell === '' ? [] : explode('|', $cell) as $part) {
            [$name, $instruction] = array_map('trim', explode('=', $part, 2) + [1 => '']);
            $name = strtolower($name);
            if (!isset(self::DEFAULT_INSTRUCTIONS[$name]) || isset($params[$name])) {
                $problems[] = "{$where}: params may name target and item, once each.";
                continue;
            }
            if ($instruction !== '' && !self::plainText($instruction, 1, 200)) {
                $problems[] = "{$where}: the {$name} instruction must be at most 200 characters.";
                continue;
            }
            $params[$name] = $instruction === '' ? self::DEFAULT_INSTRUCTIONS[$name] : $instruction;
        }

        return $params;
    }

    /**
     * Returns who already uses a wire name, or null when $owner may take it.
     *
     * A plugin's PHP actions are checked only for CSV sources: while a plugin's manifest is read, the registry
     * being replaced may still list that plugin's own older actions. For the same reason a plugin owner is
     * checked against the stored CSV actions only: reading every imported action loads the plugin registry,
     * which would rebuild it again from inside its own rebuild.
     */
    private static function nameTakenBy(string $id, string $owner): ?string
    {
        if (in_array($id, ActionEligibility::actionIds(), true) || ActionRegistry::find($id) !== null) {
            return 'a built-in action';
        }
        if (!str_starts_with($owner, ImportedActions::OWNER_PREFIX)) {
            try {
                foreach (ActionImportDAO::readAll() as $row) {
                    if ($row['id'] === $id) {
                        return $row['owner'];
                    }
                }
            } catch (Throwable) {
                return null;
            }

            return null;
        }
        $imported = ImportedActions::find($id);
        if ($imported !== null && $imported['owner'] !== $owner) {
            return $imported['owner'];
        }
        try {
            $registry = PluginManager::createDefault()->loadRegistry();
            foreach ($registry->ids() as $pluginId) {
                if (in_array($id, $registry->plugin($pluginId)['provides']['actions'] ?? [], true)) {
                    return 'plugin ' . $pluginId;
                }
            }
        } catch (Throwable) {
            return null;
        }

        return null;
    }

    /**
     * Tells whether a value is one line of text within the lengths, without control characters.
     */
    private static function plainText(string $value, int $min, int $max): bool
    {
        $length = mb_strlen($value, 'UTF-8');

        return $length >= $min && $length <= $max && preg_match('/\p{C}/u', $value) !== 1;
    }

    /**
     * Reads an enabled cell: empty is true; true, yes, 1, false, no and 0 in any case. Null for anything else.
     */
    private static function flag(string $cell): ?bool
    {
        return match (strtolower($cell)) {
            '', 'true', 'yes', '1' => true,
            'false', 'no', '0' => false,
            default => null,
        };
    }
}
