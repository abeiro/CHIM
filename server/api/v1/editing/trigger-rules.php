<?php

/**
 * Serves the trigger rule routes of /api/v1/edit as one self-contained leaf.
 *
 * api/index.php routes /edit/trigger-rules here before any plugin hook and
 * before the generic edit route. $key holds the path segments after
 * /edit/trigger-rules:
 * - GET    /edit/trigger-rules            {"rules", "choices", "limits", "director"}
 * - GET    /edit/trigger-rules/activity   {"fires", "moments"}, newest first
 * - POST   /edit/trigger-rules            creates a rule (201)
 * - PATCH  /edit/trigger-rules/{id}       replaces a rule with the whole new rule
 * - DELETE /edit/trigger-rules/{id}       deletes a rule and its fires (204)
 *
 * Reads answer anyone, like the generic edit routes. A change needs
 * LocalAccess (403 forbidden), then SameOriginRequest with X-Chevo-Request:
 * trigger-rules-edit (403 invalid_origin). See managers/TriggerManager/README.md.
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Lib\LocalAccess;
use Chevo\Lib\Logger;
use Chevo\Lib\RequestBody;
use Chevo\Lib\SameOriginRequest;
use Chevo\Managers\TriggerManager\TriggerRuleEditor;

require_once __DIR__ . '/../../../vendor/autoload.php';

/**
 * Answers one trigger rule request; it never throws.
 *
 * @param list<string> $key The path after /edit/trigger-rules.
 */
function handleTriggerRuleEdit(string $method, array $key): void
{
    header('Cache-Control: no-store');
    if ($method !== 'GET' && !LocalAccess::allows($_SERVER)) {
        sendJsonResponse(403, ['error' => 'forbidden']);
        return;
    }
    $activity = $key === ['activity'];
    $id = count($key) === 1 && preg_match('/\A[1-9][0-9]{0,9}\z/', $key[0]) === 1 ? (int) $key[0] : null;
    if ($key !== [] && !$activity && $id === null) {
        sendJsonResponse(404, ['error' => 'Unknown trigger rule path.']);
        return;
    }
    $allowed = match (true) {
        $key === [] => ['GET', 'POST'],
        $activity => ['GET'],
        default => ['PATCH', 'DELETE'],
    };
    if (!in_array($method, $allowed, true)) {
        header('Allow: ' . implode(', ', $allowed));
        sendJsonResponse(405, ['error' => 'Method not allowed. Use ' . implode(' or ', $allowed) . '.']);
        return;
    }
    if ($method !== 'GET' && !SameOriginRequest::check($_SERVER, 'trigger-rules-edit')) {
        sendJsonResponse(403, ['error' => 'invalid_origin']);
        return;
    }

    $rule = null;
    if ($method === 'POST' || $method === 'PATCH') {
        try {
            RequestBody::limit(TriggerRuleEditor::MAX_BODY_BYTES);
            $rule = TriggerRuleEditor::readRule(RequestBody::read());
        } catch (InvalidArgumentException $exception) {
            // These messages are fixed texts of the validators and never echo the request.
            sendJsonResponse(400, ['error' => $exception->getMessage()]);
            return;
        }
    }

    try {
        Database::boot();
        $editor = new TriggerRuleEditor();
        if ($method === 'GET') {
            sendJsonResponse(200, $activity ? $editor->activity() : $editor->page());
            return;
        }
        if ($method === 'DELETE') {
            if (!$editor->delete((int) $id)) {
                sendJsonResponse(404, ['error' => 'unknown_rule']);
                return;
            }
            http_response_code(204);
            return;
        }
        $saved = $method === 'POST' ? $editor->create($rule) : $editor->replace((int) $id, $rule);
        if ($saved === null) {
            sendJsonResponse(404, ['error' => 'unknown_rule']);
        } elseif (is_string($saved)) {
            sendJsonResponse(409, ['error' => $saved]);
        } else {
            sendJsonResponse($method === 'POST' ? 201 : 200, $saved);
        }
    } catch (Throwable $exception) {
        Logger::log(Logger::ERROR, 'EditApi', 'trigger_rule_edit_failed (' . $exception::class . ')');
        sendJsonResponse(500, ['error' => 'The trigger rules could not be read or saved.']);
    }
}
