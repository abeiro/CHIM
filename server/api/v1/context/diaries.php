<?php

/**
 * Reads the active load's NPC diaries for the in-game Diaries page; this endpoint performs no mutation.
 *
 * POST /api/v1/context/diaries with one of:
 *   {"type": "diary.diarists", "playthrough_id", "session_id"}
 *       the NPCs with entries, most recent writer first (RequestedDiaries::diarists).
 *   {"type": "diary.book", "playthrough_id", "session_id", "character_id", "offset"?}
 *       one page of that NPC's diary book, newest first (RequestedDiaries::book).
 * Automatic entries are included, so the page shows every entry the server's Diaries page can show.
 */
declare(strict_types=1);

use Chim\Core\DbManager\Database;
use Chim\Lib\RequestBody;
use Chim\Managers\Diary\RequestedDiaries;

require_once __DIR__ . '/../../../vendor/autoload.php';
header('Cache-Control: no-store');
try {
    RequestBody::limit(1024);
    $body = RequestBody::read();
    if ($body === false || strlen($body) > 1024) {
        throw new InvalidArgumentException();
    }
    $input = json_decode($body, true, 4, JSON_THROW_ON_ERROR);
    if (!is_array($input)) {
        throw new InvalidArgumentException();
    }
    $values = ['playthrough_id' => $input['playthrough_id'] ?? null, 'session_id' => $input['session_id'] ?? null, 'include_automatic' => true];
    $type = $input['type'] ?? null;
    if ($type === 'diary.book') {
        $values += ['character_id' => $input['character_id'] ?? null, 'offset' => $input['offset'] ?? 0];
    } elseif ($type !== 'diary.diarists') {
        throw new InvalidArgumentException();
    }
    Database::boot();
    $diaries = new RequestedDiaries();
    sendJsonResponse(200, $type === 'diary.book' ? $diaries->book($values) : $diaries->diarists($values));
} catch (InvalidArgumentException | JsonException) {
    sendJsonResponse(400, ['error' => 'Invalid diary request.']);
} catch (DomainException) {
    sendJsonResponse(409, ['error' => 'The loaded game is no longer active.']);
} catch (Throwable $exception) {
    \Chim\Lib\Logger::log(\Chim\Lib\Logger::ERROR, 'DiaryReadApi', 'Reading the diaries failed (' . $exception::class . ')');
    sendJsonResponse(503, ['error' => 'Diaries are unavailable.']);
}
