<?php

/**
 * Answers GET /api/v1/quests/active: the player's tracked Skyrim quests and displayed objectives, read live from the game.
 *
 * Answered before the plugin host is built, so no request or response
 * filter sees it. Only this machine or a user the web server logged in may
 * use it (LocalAccess), it takes no query parameters, and no answer may be
 * cached. Nothing stored is used: without a valid live answer for the
 * current load there are no quests at all (ActiveQuestsRead).
 *
 *   200  {"checked_at": "2026-11-23T10:15:00Z", "complete": true|false, "quests": [{"plugin", "form_id", "name", "objectives": [...]}]}
 *        quests may be empty either way: complete, no tracked quest shows an objective; partial, the game listed none it found
 *   400  {"error": "bad_request"}             query parameters were sent
 *   403  {"error": "forbidden"}               not this machine and no login
 *   405  {"error": "method_not_allowed"}      not a GET
 *   503  {"error": "unavailable", "code": ...} no live answer; code is one of ActiveQuestsRead's reasons, or server_error
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Lib\LocalAccess;
use Chevo\Lib\Logger;
use Chevo\Managers\ContextManager\ActiveQuestsRead;

require_once __DIR__ . '/../../../vendor/autoload.php';

header('Cache-Control: no-store');
if (!LocalAccess::allows($_SERVER)) {
    sendJsonResponse(403, ['error' => 'forbidden']);
    return;
}
if ($method !== 'GET') {
    header('Allow: GET');
    sendJsonResponse(405, ['error' => 'method_not_allowed']);
    return;
}
if ($_GET !== []) {
    sendJsonResponse(400, ['error' => 'bad_request']);
    return;
}

try {
    Database::boot();
    $activeQuests = ActiveQuestsRead::createDefault()->read();
} catch (Throwable $exception) {
    Logger::log(Logger::ERROR, 'ActiveQuests', get_class($exception));
    $activeQuests = ['reason' => 'server_error'];
}
if (isset($activeQuests['reason'])) {
    sendJsonResponse(503, ['error' => 'unavailable', 'code' => $activeQuests['reason']]);
    return;
}
sendJsonResponse(200, $activeQuests);
