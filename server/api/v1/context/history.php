<?php

/** Returns only the active load's eligible public conversation history; this endpoint performs no mutation. */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Core\DbManager\Dao\PrismaHistoryReadDAO;
use Chevo\Lib\RequestBody;

require_once __DIR__ . '/../../../vendor/autoload.php';
header('Cache-Control: no-store');
try {
    RequestBody::limit(1024);
    $body = RequestBody::read();
    if ($body === false || strlen($body) > 1024) {
        throw new InvalidArgumentException();
    }
    $input = json_decode($body, true, 4, JSON_THROW_ON_ERROR);
    if (!is_array($input) || ($input['type'] ?? null) !== 'history.read') {
        throw new InvalidArgumentException();
    }
    Database::boot();
    sendJsonResponse(200, PrismaHistoryReadDAO::read($input['playthrough_id'] ?? null, $input['session_id'] ?? null));
} catch (InvalidArgumentException | JsonException) {
    sendJsonResponse(400, ['error' => 'Invalid history request.']);
} catch (DomainException) {
    sendJsonResponse(409, ['error' => 'The loaded game is no longer active.']);
} catch (Throwable $exception) {
    \Chevo\Lib\Logger::log(\Chevo\Lib\Logger::ERROR, 'HistoryApi', 'Reading the history failed (' . $exception::class . ')');
    sendJsonResponse(503, ['error' => 'History is unavailable.']);
}
