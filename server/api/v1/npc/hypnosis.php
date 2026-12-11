<?php

/**
 * The chat's Hypnosis: rewrites the addressed NPC's personality, speech style and goals from the player's instruction, or undoes that.
 *
 * The body and the answers are described in NpcHypnosisRequest. The target must be the actor of that NPC in the
 * game the server follows (NpcHypnosis::targets()).
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Core\DbManager\Editor\EntityEditor;
use Chevo\Lib\RequestBody;
use Chevo\Managers\CharacterManager\NpcHypnosis;
use Chevo\Managers\CharacterManager\NpcHypnosisRequest;

require_once __DIR__ . '/../../../vendor/autoload.php';
header('Cache-Control: no-store');
try {
    RequestBody::limit(NpcHypnosisRequest::MAX_BODY_BYTES);
    $body = RequestBody::read();
} catch (Throwable) {
    $body = false;
}
[$status, $answer] = NpcHypnosisRequest::handle(
    (string) ($_SERVER['CONTENT_TYPE'] ?? ''),
    is_string($body) ? $body : false,
    static fn (): NpcHypnosis => new NpcHypnosis(EntityEditor::createDefault()),
    static function (mixed $playthrough, mixed $session, mixed $rid, mixed $characterId): bool {
        Database::boot();

        return NpcHypnosis::targets($playthrough, $session, $rid, $characterId);
    },
    static fn (int $characterId): array => NpcHypnosis::shadowedFields($characterId)
);
sendJsonResponse($status, $answer);
