<?php

/**
 * Answers an ordinary push-to-talk or open mic target question without creating dialogue.
 *
 * A transcript that opens with exactly one candidate's name (SpeechTarget::namedAtStart()) is answered
 * with that candidate and no connector is asked; otherwise the speech.target_connector_id connector decides.
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Core\Entities\System\Playthrough;
use Chevo\Lib\RequestBody;
use Chevo\Managers\ConfigManager\ConfigManager;
use Chevo\Managers\DecisionManager\SpeechTarget;
use Chevo\Managers\DecisionManager\TypedChoice;

header('Cache-Control: no-store');
$id = null;
try {
    $body = RequestBody::read();
    $input = SpeechTarget::parse($body === false ? '' : $body);
    Database::boot();
    $config = new ConfigManager();
    $connectorId = ConfigManager::usableDecisionConnectorId($config->get(ConfigManager::SPEECH_TARGET_CONNECTOR_ID));
    // Fence both ends without holding a timeline lock across the provider call.
    $sessionCurrent = static fn (): bool => (
        Playthrough::withActivePlaythrough(
            $input['playthrough_id'],
            static fn (): bool => Playthrough::companionCommentSessionMatches($input['playthrough_id'], $input['session_id']),
        )['result'] ?? false
    ) === true;
    // A line that opens with one candidate's name goes to that candidate without asking any connector.
    $named = SpeechTarget::namedAtStart($input);
    if ($named !== null) {
        $id = $sessionCurrent() ? $named : null;
    } elseif ($connectorId !== null) {
        // A saved Jev connector is always asked. An empty value or a saved chat ID stays local. decisions.enabled does not gate this path.
        if ($sessionCurrent()) {
            $service = TypedChoice::forJevConnector($connectorId, honorDecisionsSwitch: false);
            // The built-in cap is the whole-call limit. Closing the connection still cancels the call.
            $id = SpeechTarget::choose(
                $input,
                $service->choose(...),
                SpeechTarget::MAX_TIMEOUT_MS,
                static fn (): bool => connection_aborted() !== 0,
            );
            if ($id !== null && !$sessionCurrent()) {
                $id = null;
            }
        }
    }
} catch (Throwable $exception) {
    \Chevo\Lib\Logger::log(\Chevo\Lib\Logger::WARN, 'SpeechTargetApi', 'Listener routing failed; the game routes the line itself (' . $exception::class . ')');
    // The game can still route the line locally. Never log the transcript, candidate list or provider body.
    $id = null;
}

sendJsonResponse(200, ['type' => 'speech.target', 'id' => $id]);
