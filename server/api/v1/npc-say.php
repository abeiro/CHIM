<?php

/**
 * Answers POST /api/v1/npc-say: one fixed line spoken in game by an NPC, for the NPC editor's Actions tab.
 *
 * Answered before the plugin host is built, so no request or response
 * filter sees it. Any browser that reaches the server may use it. The body is JSON from a page of this server
 * (SameOriginRequest, X-Chim-Request: npc-say) and names exactly character_id and text (1 to 500 characters).
 * The line is voiced with the NPC's own voice and sent as plugin.say through HostGameService, as NPC plans do;
 * a line whose voice fails goes as text only. It is not written to the dialogue history.
 *
 *   200  {"state":"sent"}         the game took the line
 *   200  {"state":"not_sent"}     no game is loaded, the NPC has no actor, the rate was reached or the game did not take it
 *   400  {"error":"bad_request"}
 *   403  {"error":"forbidden"|"invalid_origin"}
 *   405  {"error":"method_not_allowed"}
 */
declare(strict_types=1);

use Chim\Core\DbManager\Database;
use Chim\Lib\LocalAccess;
use Chim\Lib\Logger;
use Chim\Lib\RequestBody;
use Chim\Lib\SameOriginRequest;
use Chim\Managers\PluginManager\HostGameService;
use Chim\Managers\PluginManager\HostTtsService;

if ((get_included_files()[0] ?? null) === __FILE__) {
    http_response_code(404);
    header('Cache-Control: no-store');
    return;
}

require_once __DIR__ . '/../../vendor/autoload.php';

// The plugin id the editor's lines are stored and rated under, as NPC plans use their own.
$npcSayPluginId = 'chim-npc-editor';

header('Cache-Control: no-store');
header('X-Content-Type-Options: nosniff');
if (!LocalAccess::allows($_SERVER)) {
    sendJsonResponse(403, ['error' => 'forbidden']);
    return;
}
if ($method !== 'POST') {
    header('Allow: POST');
    sendJsonResponse(405, ['error' => 'method_not_allowed']);
    return;
}
if (!SameOriginRequest::check($_SERVER, 'npc-say')) {
    sendJsonResponse(403, ['error' => 'invalid_origin']);
    return;
}
RequestBody::limit(4096);
$body = RequestBody::read();
try {
    $values = is_string($body) && $_GET === [] ? json_decode($body, true, 2, JSON_THROW_ON_ERROR) : null;
} catch (JsonException) {
    $values = null;
}
$keys = is_array($values) ? array_keys($values) : [];
sort($keys);
if ($keys !== ['character_id', 'text'] || !is_int($values['character_id']) || $values['character_id'] < 1
    || $values['character_id'] > 2147483647 || !is_string($values['text'])
) {
    sendJsonResponse(400, ['error' => 'bad_request']);
    return;
}

try {
    $text = HostTtsService::checkedText($values['text']);
    Database::boot();
    $sent = (new HostGameService($npcSayPluginId))->say($values['character_id'], $text);
} catch (InvalidArgumentException) {
    sendJsonResponse(400, ['error' => 'bad_request']);
    return;
} catch (Throwable $exception) {
    Logger::log(Logger::ERROR, 'NpcSay', get_class($exception));
    $sent = false;
}
sendJsonResponse(200, ['state' => $sent ? 'sent' : 'not_sent']);
