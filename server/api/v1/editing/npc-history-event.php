<?php

/**
 * Serves one addressed note in an NPC's history, as one self-contained leaf.
 *
 * POST   /api/v1/edit/npc-history/{playthrough_id}/{owner_id}/events
 *        {"text", "recipient_ids"} → 201 {"item", "recipients"}
 * DELETE /api/v1/edit/npc-history/{playthrough_id}/{owner_id}/events/{event_id}
 *        → 200 {"removed", "remaining"}
 *
 * api/index.php routes an exact events tail here, before any plugin hook
 * and before the generic npc-history snapshot. The leaf needs only
 * sendJsonResponse() from api/index.php. Local access is required. A change
 * also needs the same-origin marker npc-history-event. Recorded game events
 * are not changed.
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Lib\LocalAccess;
use Chevo\Lib\Logger;
use Chevo\Lib\RequestBody;
use Chevo\Lib\SameOriginRequest;
use Chevo\Managers\ContextManager\NpcHistoryEvent;

if ((get_included_files()[0] ?? null) === __FILE__) {
    http_response_code(404);
    header('Cache-Control: no-store');
    header('X-Content-Type-Options: nosniff');
    return;
}

require_once __DIR__ . '/../../../vendor/autoload.php';

/**
 * Answers one create or removal after access, method, origin and body checks.
 */
function handleNpcHistoryEvent(string $method, string $playthroughId, int $ownerId, ?int $eventId): void
{
    header('Cache-Control: no-store');
    header('X-Content-Type-Options: nosniff');
    if (!LocalAccess::allows($_SERVER)) {
        sendJsonResponse(403, ['error' => 'forbidden']);
        return;
    }
    $allowed = $eventId === null ? 'POST' : 'DELETE';
    if ($method !== $allowed) {
        header('Allow: ' . $allowed);
        sendJsonResponse(405, ['error' => 'method_not_allowed']);
        return;
    }
    if (!SameOriginRequest::check($_SERVER, NpcHistoryEvent::MARKER)) {
        sendJsonResponse(403, ['error' => 'invalid_origin']);
        return;
    }
    if ($_GET !== []) {
        sendJsonResponse(400, ['error' => 'invalid_query']);
        return;
    }

    try {
        $request = null;
        if ($method === 'POST') {
            RequestBody::limit(24576);
            $raw = RequestBody::read();
            if ($raw === false || strlen($raw) > 24576) {
                sendJsonResponse(400, ['error' => 'The request body is missing or too large.']);
                return;
            }
            $decoded = json_decode($raw, true, 8, JSON_THROW_ON_ERROR);
            if (!is_array($decoded)) {
                throw new InvalidArgumentException('The request must be {"text", "recipient_ids"}.');
            }
            $request = NpcHistoryEvent::readRequest($decoded);
        }

        Database::boot();
        $result = $request === null
            ? NpcHistoryEvent::remove($playthroughId, $ownerId, (int) $eventId)
            : NpcHistoryEvent::create($playthroughId, $ownerId, $request['text'], $request['recipient_ids']);
        sendJsonResponse($result['status'], $result['body']);
    } catch (JsonException) {
        sendJsonResponse(400, ['error' => 'The request must be valid JSON.']);
    } catch (InvalidArgumentException $exception) {
        sendJsonResponse(400, ['error' => $exception->getMessage()]);
    } catch (Throwable $exception) {
        Logger::log(Logger::ERROR, 'NpcHistoryEvent', 'npc_history_event_failed (' . $exception::class . ')');
        sendJsonResponse(500, ['error' => 'The NPC history note could not be saved.']);
    }
}
