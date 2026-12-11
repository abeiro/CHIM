<?php

/**
 * Admits one player-initiated Interact composition run.
 *
 * POST /api/v1/interact/runs
 *
 * The body is at most 4 KiB. A request already stored for this session is
 * answered from that row before today's composition is read. An exact match
 * answers duplicate. This route does not execute an effect or write context.
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Lib\Logger;
use Chevo\Lib\RequestBody;
use Chevo\Managers\InteractManager\InteractRuns;

require_once __DIR__ . '/../../../vendor/autoload.php';

header('Cache-Control: no-store');

try {
    $body = RequestBody::read();
    if ($body === false || strlen($body) > InteractRuns::MAX_BODY_BYTES) {
        throw new InvalidArgumentException('The interact run is missing or too large.');
    }
    $input = json_decode($body, true, 8, JSON_THROW_ON_ERROR);
    if (!is_array($input) || array_is_list($input)) {
        throw new InvalidArgumentException('The interact run must be a JSON object.');
    }
    Database::boot();
    $result = InteractRuns::admit($input);
    sendJsonResponse($result['status'], $result['body']);
} catch (JsonException|InvalidArgumentException $exception) {
    sendJsonResponse(400, ['error' => $exception->getMessage()]);
} catch (Throwable $exception) {
    Logger::log(Logger::ERROR, 'InteractRun', $exception->getMessage());
    sendJsonResponse(503, ['error' => 'Interact runs are unavailable.']);
}
