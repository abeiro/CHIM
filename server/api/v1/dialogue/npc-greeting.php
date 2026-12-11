<?php

/**
 * Answers one dialogue.npc_greeting request, then writes the admitted line after the game has its answer.
 *
 * Required from api/v1/dialogue/request.php. A refused greeting is 200
 * {"type":"dialogue.npc_greeting","status":"skipped","reason":...}. An admitted
 * one is 202. The reason is one of busy, disabled, stale, too_soon,
 * unsupported, or already_played. Only busy is retryable. The server does not
 * generate a replacement.
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Managers\ContextManager\NpcGreetingDialogue;

if (($route ?? 'dialogue/request') !== 'dialogue/request' || ($privateCompanionComment ?? true) !== true
    || strlen($body) > NpcGreetingDialogue::MAX_BODY_BYTES) {
    throw new InvalidArgumentException('Invalid NPC greeting request.');
}
$greetingInput = NpcGreetingDialogue::validate($input);
Database::boot();
$greetings = NpcGreetingDialogue::createDefault();
$greetingDecision = $greetings->accept($greetingInput);
if ($greetingDecision['outcome'] === NpcGreetingDialogue::INACTIVE) {
    sendErrorResponse(409, 'inactive_playthrough');
    return;
}
if ($greetingDecision['outcome'] !== NpcGreetingDialogue::ACCEPTED) {
    sendJsonResponse(200, [
        'type' => NpcGreetingDialogue::TYPE,
        'status' => 'skipped',
        'reason' => $greetingDecision['reason'],
    ]);
    return;
}

sendAcceptedResponse();
$greetings->generate($greetingInput, $greetingDecision);
