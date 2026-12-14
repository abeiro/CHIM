<?php

/**
 * Checks and answers /api/v1/edit/action-import (the Actions tab) and /api/v1/actions/import (the game), apart from HTTP.
 *
 * Edit routes, local and same-origin only (X-Chim-Request: action-import on a change):
 * - GET    /                     {"sources": [...]}: each imported source with its actions
 * - POST   /preview              {"source", "csv"} → the preview, with digest
 * - POST   /                     {"source", "csv", "digest"} → what happened to each action
 * - GET    /{owner}/export       {"file_name", "csv"}
 * - DELETE /{owner}              deletes the source's actions and their edits
 * - DELETE /{owner}/{id}         deletes one action and its edits
 * - DELETE /core[/{id}]          refused with 409 vanilla_protected: a built-in can be reset, never deleted
 *
 * Game route: POST /api/v1/actions/import {"files": [{"name", "csv"}]}, the loose Data/CHIM/*_actions.csv files the
 * game found when a session started. Each file is applied on its own; a file with problems is skipped and reported.
 */
declare(strict_types=1);

namespace Chim\Managers\ActionsManager;

use Chim\Core\DbManager\Dao\ActionImportDAO;
use Chim\Lib\LocalAccess;
use Chim\Lib\Logger;
use Chim\Lib\SameOriginRequest;
use InvalidArgumentException;
use JsonException;
use Throwable;

final class ActionImportEditor
{
    public const MARKER = 'action-import';
    public const MAX_BODY_BYTES = 300000;
    public const MAX_GAME_BODY_BYTES = 2097152;
    public const MAX_GAME_FILES = 16;

    /**
     * Returns why an edit request is refused before any database work, or null when it may go on.
     *
     * @param array<string, mixed> $server
     */
    public static function refusal(array $server, string $method): ?string
    {
        if (!LocalAccess::allows($server)) {
            return 'forbidden';
        }

        return $method !== 'GET' && !SameOriginRequest::check($server, self::MARKER) ? 'invalid_origin' : null;
    }

    /**
     * Reads the edit path and returns its kind and the methods it accepts, or null for an unknown path.
     *
     * @param list<string> $segments
     * @return array{kind: string, methods: list<string>, owner?: string, id?: string}|null
     */
    public static function path(array $segments): ?array
    {
        if ($segments === [] || $segments === ['']) {
            return ['kind' => 'sources', 'methods' => ['GET', 'POST']];
        }
        if ($segments === ['preview']) {
            return ['kind' => 'preview', 'methods' => ['POST']];
        }
        $owner = $segments[0];
        if ($owner === ActionMetadata::OWNER && count($segments) <= 2) {
            return ['kind' => 'vanilla', 'methods' => ['DELETE'], 'owner' => $owner];
        }
        if (preg_match('/\Aimport_[a-z0-9]{1,24}\z/', $owner) !== 1 || count($segments) > 2) {
            return null;
        }
        if (count($segments) === 1) {
            return ['kind' => 'source', 'methods' => ['DELETE'], 'owner' => $owner];
        }
        if ($segments[1] === 'export') {
            return ['kind' => 'export', 'methods' => ['GET'], 'owner' => $owner];
        }

        return ActionMetadata::acceptsActionId($segments[1])
            ? ['kind' => 'action', 'methods' => ['DELETE'], 'owner' => $owner, 'id' => $segments[1]]
            : null;
    }

    /**
     * Runs one checked edit request and returns its HTTP status and JSON body.
     *
     * @param array{kind: string, owner?: string, id?: string} $path
     * @return array{status: int, body: array<string, mixed>}
     * @throws InvalidArgumentException When the body is not one this route accepts, or the file is refused.
     */
    public static function answer(array $path, string $method, string|false|null $body): array
    {
        if ($path['kind'] === 'sources' && $method === 'GET') {
            return ['status' => 200, 'body' => ['sources' => self::sources()]];
        }
        if ($path['kind'] === 'preview' || $path['kind'] === 'sources') {
            $values = self::object($body);
            $source = $values['source'] ?? null;
            $csv = $values['csv'] ?? null;
            if (!is_string($source) || !is_string($csv)) {
                throw new InvalidArgumentException('Send the source name and the CSV text.');
            }
            if ($path['kind'] === 'preview') {
                return ['status' => 200, 'body' => ActionImport::preview($source, $csv, ActionImport::ORIGIN_UPLOAD)];
            }
            $digest = $values['digest'] ?? null;
            if (!is_string($digest) || preg_match('/\A[0-9a-f]{64}\z/', $digest) !== 1) {
                throw new InvalidArgumentException('Preview the file first, then import the reviewed preview.');
            }
            $result = ActionImport::apply($source, $csv, ActionImport::ORIGIN_UPLOAD, $digest);
            Logger::log(Logger::INFO, 'ActionImport', 'action_import_upload owner=' . $result['owner']
                . ' added=' . count($result['added']) . ' updated=' . count($result['updated']) . ' removed=' . count($result['removed']));

            return ['status' => 200, 'body' => $result];
        }
        if ($path['kind'] === 'vanilla' || ($path['kind'] === 'action' && ActionBase::isVanilla((string) $path['id']))) {
            return ['status' => 409, 'body' => [
                'error' => 'vanilla_protected',
                'message' => 'Built-in actions cannot be deleted. Use Reset to default to undo your edits.',
            ]];
        }
        $owner = (string) $path['owner'];
        if ($path['kind'] === 'export') {
            $source = substr($owner, strlen(ImportedActions::OWNER_PREFIX));

            return ['status' => 200, 'body' => ['file_name' => $source . '_actions.csv', 'csv' => ActionImport::export($owner)]];
        }
        if ($path['kind'] === 'action') {
            $deleted = ActionImportDAO::deleteAction($owner, (string) $path['id']);
            ImportedActions::forget();

            return $deleted ? ['status' => 200, 'body' => ['deleted' => 1]] : ['status' => 404, 'body' => ['error' => 'No such imported action.']];
        }
        $deleted = ActionImportDAO::deleteOwner($owner);
        ImportedActions::forget();

        return $deleted > 0 ? ['status' => 200, 'body' => ['deleted' => $deleted]] : ['status' => 404, 'body' => ['error' => 'No such import source.']];
    }

    /**
     * Applies the CSV files the game found and returns each file's outcome. A refused file changes nothing.
     *
     * @return array{files: list<array<string, mixed>>}
     * @throws InvalidArgumentException When the body is not {"files": [{"name", "csv"}]}.
     */
    public static function fromGame(string|false|null $body): array
    {
        $files = self::object($body)['files'] ?? null;
        if (!is_array($files) || !array_is_list($files) || count($files) > self::MAX_GAME_FILES) {
            throw new InvalidArgumentException('Send {"files": [{"name", "csv"}]} with at most ' . self::MAX_GAME_FILES . ' files.');
        }
        $answers = [];
        $sources = [];
        foreach ($files as $file) {
            $name = is_array($file) ? ($file['name'] ?? null) : null;
            $csv = is_array($file) ? ($file['csv'] ?? null) : null;
            if (!is_string($name) || !is_string($csv) || !str_ends_with(strtolower($name), '_actions.csv')) {
                $answers[] = ['name' => is_string($name) ? $name : '', 'status' => 'refused', 'problems' => ['A file needs a <source>_actions.csv name and its text.']];
                continue;
            }
            // Two files of one batch never replace each other's actions; the first in name order keeps the source.
            $source = ActionImport::sourceOf($name);
            if ($source !== null && isset($sources[$source])) {
                $answers[] = ['name' => $name, 'status' => 'refused', 'problems' => ['Another file in this folder already uses the source ' . $source . '.']];
                continue;
            }
            if ($source !== null) {
                $sources[$source] = true;
            }
            try {
                $result = ActionImport::apply($name, $csv, ActionImport::ORIGIN_GAME_FILE);
                $answers[] = ['name' => $name, 'status' => 'applied'] + $result;
                if ($result['added'] !== [] || $result['updated'] !== [] || $result['removed'] !== []) {
                    Logger::log(Logger::INFO, 'ActionImport', 'action_import_game file=' . $name . ' added=' . count($result['added'])
                        . ' updated=' . count($result['updated']) . ' removed=' . count($result['removed']));
                }
            } catch (InvalidArgumentException $exception) {
                Logger::log(Logger::INFO, 'ActionImport', 'action_import_game_refused file=' . $name . ' ' . $exception->getMessage());
                $answers[] = ['name' => $name, 'status' => 'refused', 'problems' => [$exception->getMessage()]];
            } catch (Throwable $exception) {
                // One file that fails in the database leaves the other files of the batch to be applied.
                Logger::log(Logger::ERROR, 'ActionImport', 'action_import_game_failed file=' . $name . ' (' . $exception::class . ')');
                $answers[] = ['name' => $name, 'status' => 'failed', 'problems' => ['The file could not be stored.']];
            }
        }

        return ['files' => $answers];
    }

    /**
     * Lists each imported source: owner, source name, origin, newest change and its actions with their status.
     *
     * @return list<array<string, mixed>>
     */
    private static function sources(): array
    {
        $sources = [];
        foreach (ImportedActions::all() as $action) {
            $owner = $action['owner'];
            $sources[$owner] ??= [
                'owner' => $owner,
                'source' => $action['origin'] === 'plugin' ? $owner : substr($owner, strlen(ImportedActions::OWNER_PREFIX)),
                'origin' => $action['origin'],
                'actions' => [],
            ];
            $effective = ActionMetadata::effective($owner, $action['id']);
            $sources[$owner]['actions'][] = [
                'id' => $action['id'],
                'label' => $effective['values']['label'] ?? $action['label'],
                'import_version' => $action['import_version'],
                'enabled' => ($effective['values']['enabled'] ?? false) === true,
                'edited' => ($effective['supplied'] ?? []) !== [],
                'script' => $action['script'],
            ];
        }

        return array_values($sources);
    }

    /**
     * Decodes a JSON object body.
     *
     * @return array<string, mixed>
     * @throws InvalidArgumentException When the body is not a JSON object.
     */
    private static function object(string|false|null $body): array
    {
        if (!is_string($body) || $body === '') {
            throw new InvalidArgumentException('A JSON object body is required.');
        }
        try {
            $values = json_decode($body, true, 8, JSON_THROW_ON_ERROR);
        } catch (JsonException) {
            throw new InvalidArgumentException('The body is not valid JSON.');
        }
        if (!is_array($values) || array_is_list($values)) {
            throw new InvalidArgumentException('The body must be a JSON object.');
        }

        return $values;
    }
}
