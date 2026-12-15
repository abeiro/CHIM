<?php

/**
 * Stores an NPC headshot the plugin rendered by itself and links it as that NPC's portrait, without describing it.
 *
 * Included by describe.php for a checked JPEG ($image) with X-Chim-Vision-Mode: portrait. Headers:
 * X-Chim-Playthrough-Id (UUID), X-Chim-Subject-Rid (the NPC) and optionally X-Chim-Portrait-Refresh: 1. The plugin
 * captures each NPC once, so a portrait already linked (an earlier headshot or a Soulgaze capture) is kept unless the
 * player asked to refresh it. No vision model is called, and frames are stored whatever vision.gallery.keep_images says,
 * because the picture is a render of the NPC alone, never a screenshot of the player's game.
 *
 *   200  {"type":"npc.portrait","outcome":"stored"|"kept","portrait_image_id"}
 *   200  {"type":"npc.portrait","outcome":"unknown_npc"|"inactive"}
 *   400  malformed headers
 *   503  the gallery could not store the picture
 */
declare(strict_types=1);

use Chim\Core\DbManager\Dao\SoulgazeImageDAO;
use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\Npc;
use Chim\Core\Entities\System\Playthrough;
use Chim\Lib\Logger;
use Chim\Managers\ReferenceResolver\RuntimeId;
use Chim\Managers\ReferenceResolver\RuntimeReferenceResolver;
use Chim\Managers\VisionManager\Gallery;

$playthroughId = $_SERVER['HTTP_X_CHIM_PLAYTHROUGH_ID'] ?? null;
$subject = RuntimeId::tryParse($_SERVER['HTTP_X_CHIM_SUBJECT_RID'] ?? null);
if (!is_string($playthroughId) || preg_match('/\A[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\z/', $playthroughId) !== 1
    || $subject === null || $subject->isPlayer()) {
    throw new InvalidArgumentException('A playthrough and an NPC are required.');
}
$refresh = ($_SERVER['HTTP_X_CHIM_PORTRAIT_REFRESH'] ?? '') === '1';

Database::boot();
$outcome = Playthrough::withActivePlaythrough($playthroughId, static function () use ($subject): ?array {
    $resolution = RuntimeReferenceResolver::createDefault()->resolve('actor', $subject->value);
    if (!$resolution->isResolved() || !is_int($resolution->stableId)) {
        return null;
    }
    $npc = Npc::findByCharacterId($resolution->stableId);

    return $npc === null ? null : ['id' => $resolution->stableId, 'name' => $npc->getCanonicalName()];
});
if ($outcome['outcome'] !== Playthrough::ACCEPTED) {
    sendJsonResponse(200, ['type' => 'npc.portrait', 'outcome' => 'inactive']);
    return;
}
$npc = $outcome['result'];
if ($npc === null) {
    sendJsonResponse(200, ['type' => 'npc.portrait', 'outcome' => 'unknown_npc']);
    return;
}
$existing = SoulgazeImageDAO::portraitsOf([$npc['id']])[$npc['id']] ?? null;
if ($existing !== null && !$refresh) {
    sendJsonResponse(200, ['type' => 'npc.portrait', 'outcome' => 'kept', 'portrait_image_id' => $existing]);
    return;
}
try {
    $imageId = Gallery::store(Gallery::portraitFrame($image), 'portrait', ['playthrough_id' => $playthroughId,
        'subject_kind' => 'npc', 'subject_id' => $npc['id'], 'subject_name' => $npc['name']]);
} catch (Throwable $error) {
    Logger::log(Logger::WARN, 'NpcPortraitApi', 'An NPC headshot was not stored (' . $error::class . ': ' . $error->getMessage() . ').');
    sendJsonResponse(503, ['error' => 'The portrait could not be stored.']);
    return;
}
if (!SoulgazeImageDAO::setPortrait($npc['id'], $imageId)) {
    sendJsonResponse(200, ['type' => 'npc.portrait', 'outcome' => 'unknown_npc']);
    return;
}
sendJsonResponse(200, ['type' => 'npc.portrait', 'outcome' => 'stored', 'portrait_image_id' => $imageId]);
