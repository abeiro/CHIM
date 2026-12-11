<?php

/**
 * Accepts one npc.add request, responds immediately, then registers the NPC.
 *
 * The result (character_id, who manages the NPC, and whether it is active) is
 * not returned here: it is pushed to the DLL over WebSocket as npc.add.result
 * once registration ends. Context events that named the actor before it was
 * stored are then given its character_id.
 *
 * The body is {type, session_id, request_id, gamets, npc}. session_id (the
 * load the DLL is playing) and request_id (new for each attempt) are
 * required UUIDs, checked before the 202 like the rest of the shape, so a
 * request without them is a 400 with no database access. Both are kept
 * unchanged and echoed at the top level of every npc.add.result. The server
 * stores neither and keeps no receipt: each accepted request is registered
 * once, as it arrives.
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Lib\Logger;
use Chevo\Managers\ContextManager\ContextManager;
use Chevo\Managers\NpcRegistration\NpcRegistrar;
use Chevo\Managers\NpcRegistration\NpcRegistrationRequest;
use Chevo\Managers\NpcRegistration\NpcRegistrationResult;
use Chevo\Lib\RequestBody;

require_once __DIR__ . '/../../../vendor/autoload.php';

try {
    $body = RequestBody::read();
    if ($body === false || strlen($body) > 65536) {
        throw new InvalidArgumentException('The request body is missing or too large.');
    }

    $input = json_decode($body, true, 8, JSON_THROW_ON_ERROR);
    if (!is_array($input) || ($input['type'] ?? null) !== 'npc.add') {
        throw new InvalidArgumentException('The request type must be npc.add.');
    }
    $request = NpcRegistrationRequest::fromArray(
        $input['npc'] ?? null,
        $input['gamets'] ?? null,
        $input['session_id'] ?? null,
        $input['request_id'] ?? null
    );
} catch (JsonException|InvalidArgumentException $exception) {
    sendJsonResponse(400, ['error' => $exception->getMessage()]);
    return;
}

sendAcceptedResponse();

// Keep the PHP process alive after the DLL connection closes.
ignore_user_abort(true);
try {
    Database::boot();
    $managed = NpcRegistrar::createDefault()->register($request)->status === NpcRegistrationResult::MANAGED;
    // Events sent right after npc.add may have been stored before the NPC; they get its character_id now.
    if ($managed) {
        ContextManager::createDefault()->resolvePendingReferencesTo($request->rid->value);
    }
} catch (Throwable $exception) {
    // Only setup errors reach here; the registrar answers the DLL for every other failure.
    Logger::log(Logger::ERROR, 'NpcApi', $exception->getMessage());
}

/**
 * Sends the minimal acknowledgement and closes the HTTP response body.
 */
function sendAcceptedResponse(): void
{
    $response = json_encode(['type' => 'npc.add.accepted', 'status' => 'accepted'], JSON_THROW_ON_ERROR);

    http_response_code(202);
    header('Content-Type: application/json; charset=utf-8');
    if (ob_get_level() > 0) {
        ob_end_clean();
    }
    header('Connection: close');
    header('Content-Length: ' . strlen($response));
    echo $response;
    flush();
}
