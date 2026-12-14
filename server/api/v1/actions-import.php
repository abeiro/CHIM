<?php

/**
 * Serves POST /api/v1/actions/import: the loose Data/CHIM/*_actions.csv files the game found when a session started.
 *
 * The game sends every file once per session. Each file is applied on its own (ActionImportEditor::fromGame): new
 * actions are added, an action is replaced only when its import_version rose, and actions a file no longer lists
 * are removed. A file with problems changes nothing and is reported back. It runs before any plugin filter.
 */
declare(strict_types=1);

use Chim\Core\DbManager\Database;
use Chim\Lib\Logger;
use Chim\Lib\RequestBody;
use Chim\Managers\ActionsManager\ActionImportEditor;

require_once __DIR__ . '/../../vendor/autoload.php';

/** @var string $method */
if ($method !== 'POST') {
    header('Allow: POST');
    sendJsonResponse(405, ['error' => 'Method not allowed. Use POST.']);
    return;
}
try {
    RequestBody::limit(ActionImportEditor::MAX_GAME_BODY_BYTES);
    $body = RequestBody::read();
    Database::boot();
    sendJsonResponse(200, ActionImportEditor::fromGame($body));
} catch (InvalidArgumentException $exception) {
    sendJsonResponse(400, ['error' => $exception->getMessage()]);
} catch (Throwable $exception) {
    Logger::log(Logger::ERROR, 'ActionImport', 'action_import_game_failed (' . $exception::class . ')');
    sendJsonResponse(500, ['error' => 'The action files could not be imported.']);
}
