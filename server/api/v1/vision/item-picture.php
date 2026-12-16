<?php

/**
 * Describes a Phantasm picture of an item the server asked for, and keeps the text as the item's description.
 *
 * Included by describe.php for a checked JPEG ($image) with X-Chim-Vision-Mode: item. Headers: X-Chim-Item-Plugin and
 * X-Chim-Item-Baseid, the key a "wanted" answer of vision/item gave. The item must hold that fresh claim; spending it
 * comes before the provider call, so one claim is described at most once (ItemVision::describe()). The default vision
 * connector rule chooses the connector, as for places. The picture is never stored or logged.
 *
 *   200  {"type":"vision.item","outcome":"stored","source":"picture","name"}
 *   200  {"type":"vision.item","outcome":"skipped","reason","retry_after_seconds"}: reason disabled, no_connector,
 *        no_claim, provider_failed, not_visible or replaced
 *   400  malformed headers
 *   429  another item picture is being described
 */
declare(strict_types=1);

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\IttConnector;
use Chim\Core\Entities\System\ItemDescription;
use Chim\Drivers\Itt\SceneDescription;
use Chim\Lib\Logger;
use Chim\Managers\CharacterManager\NpcVision;
use Chim\Managers\VisionManager\ItemVision;

$key = ItemDescription::canonicalKey($_SERVER['HTTP_X_CHIM_ITEM_PLUGIN'] ?? null, $_SERVER['HTTP_X_CHIM_ITEM_BASEID'] ?? null);

Database::boot();
$connectorId = NpcVision::connectorFor(null)['connector_id'];
$connector = $connectorId === null ? null : IttConnector::findById($connectorId);
$describer = $connector === null ? null : static fn (string $jpeg, string $instruction): string => SceneDescription::describe($connector, $jpeg, $instruction);

// One item picture at a time, beside Soulgaze and background frames, which have their own locks; no transaction is open during the call.
$lockPath = __DIR__ . '/../../../cache/itt-item.lock';
$lock = @fopen($lockPath, 'c');
if ($lock === false) {
    throw new RuntimeException('Item vision lock unavailable.');
}
try {
    if (!flock($lock, LOCK_EX | LOCK_NB)) {
        sendJsonResponse(429, ['error' => 'Another item picture is being described.']);
        return;
    }
    $answer = (new ItemVision())->describe($key, $describer, $image);
} finally {
    fclose($lock);
}
Logger::log(Logger::INFO, 'ItemVision', sprintf('item=%s|%s picture outcome=%s%s', $key['plugin'], $key['baseid'], $answer['outcome'],
    isset($answer['reason']) ? ' reason=' . $answer['reason'] : ''));
sendJsonResponse(200, $answer);
