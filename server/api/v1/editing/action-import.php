<?php

/**
 * Serves /api/v1/edit/action-import as one self-contained leaf: the Actions tab's CSV preview, import, export and delete.
 *
 * api/index.php routes /edit/action-import here before any plugin hook. Checks run in this order: LocalAccess (403),
 * the path (404), the method (405 with Allow), SameOriginRequest with X-Chim-Request: action-import for a change
 * (403 invalid_origin), then the query and the bounded body (400). See ActionImportEditor for the routes.
 */
declare(strict_types=1);

use Chim\Core\DbManager\Database;
use Chim\Lib\LocalAccess;
use Chim\Lib\Logger;
use Chim\Lib\RequestBody;
use Chim\Managers\ActionsManager\ActionImportEditor;

require_once __DIR__ . '/../../../vendor/autoload.php';

/**
 * Answers one action-import request; it never throws.
 *
 * @param list<string> $key The path after /edit/action-import.
 */
function handleActionImportEdit(string $method, array $key): void
{
    header('Cache-Control: no-store');
    if (!LocalAccess::allows($_SERVER)) {
        sendJsonResponse(403, ['error' => 'forbidden']);
        return;
    }
    $path = ActionImportEditor::path($key);
    if ($path === null) {
        sendJsonResponse(404, ['error' => 'Unknown action import path.']);
        return;
    }
    if (!in_array($method, $path['methods'], true)) {
        header('Allow: ' . implode(', ', $path['methods']));
        sendJsonResponse(405, ['error' => 'Method not allowed. Use ' . implode(' or ', $path['methods']) . '.']);
        return;
    }
    $refusal = ActionImportEditor::refusal($_SERVER, $method);
    if ($refusal !== null) {
        sendJsonResponse(403, ['error' => $refusal]);
        return;
    }
    try {
        if ($_GET !== []) {
            throw new InvalidArgumentException('This route accepts no query options.');
        }
        $body = null;
        if ($method === 'POST') {
            RequestBody::limit(ActionImportEditor::MAX_BODY_BYTES);
            $body = RequestBody::read();
        }
        Database::boot();
        $answer = ActionImportEditor::answer($path, $method, $body);
        sendJsonResponse($answer['status'], $answer['body']);
    } catch (InvalidArgumentException $exception) {
        sendJsonResponse(400, ['error' => $exception->getMessage()]);
    } catch (Throwable $exception) {
        Logger::log(Logger::ERROR, 'EditApi', 'action_import_edit_failed (' . $exception::class . ')');
        sendJsonResponse(500, ['error' => 'The imported actions could not be read or saved.']);
    }
}
