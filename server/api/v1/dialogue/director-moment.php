<?php

/**
 * Answers one quiet moment the game reports for the automatic director.
 *
 * The game sends dialogue.director.moment from its idle poll with the nearby
 * NPCs. The answer is immediate: a skip with a reason, or an offered moment
 * that the game may turn into one Director scene (director-scene.php with
 * moment_id) within DirectorMoments::LIFETIME_SECONDS. A
 * Decisions model judgement only runs within its chance and hourly cap, never
 * under the dialogue lock. Nothing is queued and no line is spoken here.
 * See api/v1/dialogue/PLAN.md, "Automatic director".
 */
declare(strict_types=1);

use Chim\Core\DbManager\Dao\DirectorMomentDAO;
use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\CombatBark;
use Chim\Core\Entities\System\Playthrough;
use Chim\Core\Entities\System\QueuedMessage;
use Chim\Drivers\Llm\Exception\DriverConfigurationException;
use Chim\Drivers\Llm\LLMWrapper;
use Chim\Drivers\Llm\Logging\DatabaseLlmRequestRecorder;
use Chim\Lib\Logger;
use Chim\Lib\RequestBody;
use Chim\Managers\BookManager\CompanionReading;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\ContextManager\DialogueRechat;
use Chim\Managers\DecisionManager\ChoiceQuestion;
use Chim\Managers\DecisionManager\ChoiceResult;
use Chim\Managers\DecisionManager\TypedChoice;
use Chim\Managers\PluginManager\UnpromptedSpeech;
use Chim\Managers\ReferenceResolver\RuntimeId;
use Chim\Managers\DialogueManager\DirectorMoments;

const DIRECTOR_MOMENT_TYPE = 'dialogue.director.moment';

try {
    $body = RequestBody::read();
    if ($body === false || strlen($body) > 4096) {
        throw new InvalidArgumentException('The director moment is missing or too large.');
    }
    $wire = json_decode($body, true, 8, JSON_THROW_ON_ERROR);
    if (!is_array($wire) || ($wire['type'] ?? null) !== DIRECTOR_MOMENT_TYPE) {
        throw new InvalidArgumentException('Expected a director moment.');
    }
    foreach (array_keys($wire) as $key) {
        if (!in_array($key, ['type', 'playthrough_id', 'session_id', 'chain_id', 'gamets', 'gametm', 'roster'], true)) {
            throw new InvalidArgumentException('The director moment has a field it cannot carry.');
        }
    }
    ['playthrough_id' => $playthrough, 'session_id' => $session] = dialogueSession($wire);
    $momentId = requestUuid($wire['chain_id'] ?? null, 'chain_id');
    $gamets = requiredGameTimestamp($wire['gamets'] ?? null, 'gamets');
    requiredGameTimestamp($wire['gametm'] ?? null, 'gametm');
    $roster = directorMomentRoster($wire['roster'] ?? null);
    Database::boot();

    $config = new ConfigManager();
    $setting = static fn (string $key): mixed => $config->get($key);
    $quiet = static function (string $pt, string $load) use ($config): ?string {
        $now = new DateTimeImmutable('now', new DateTimeZone('UTC'));
        if (!Playthrough::companionCommentSessionMatches($pt, $load)) {
            return 'old_load';
        }
        $director = $config->get(ConfigManager::LLM_DIRECTOR);
        try {
            LLMWrapper::forDialogue(is_int($director) ? $director : null, new DatabaseLlmRequestRecorder());
        } catch (DriverConfigurationException) {
            return 'no_director_model';
        }
        if (QueuedMessage::hasLiveInScopes(
            ['player', 'user_input', 'companion_comment', CompanionReading::QUEUE_SCOPE, 'narrator:' . $pt],
            $now,
            narratorNoticesDone: true
        ) || CompanionReading::hasPendingPassage($pt, $load)) {
            return 'busy';
        }
        if (CombatBark::open($pt)->hasLive($load, $now)) {
            return 'combat';
        }
        // An exchange the game left open without a turn for a while no longer blocks every moment.
        if (DialogueRechat::holdsFloor($pt, $now)) {
            return 'rechat';
        }
        if (DirectorMomentDAO::hasOpenScenePlan($pt, $load)) {
            return 'scene_open';
        }
        $since = DirectorMomentDAO::secondsSincePlayerRequest($pt);
        if ($since !== null && $since < (int) $config->get(ConfigManager::DIRECTOR_AUTO_QUIET_SECONDS)) {
            return 'player_recent';
        }
        if (!unpromptedSpeechAllowed($config, $pt, $now)) {
            return 'unprompted_gap';
        }

        return null;
    };
    $withLock = static function (callable $work) use ($playthrough): mixed {
        $locked = Playthrough::withActivePlaythrough($playthrough, static fn (): mixed => $work(), serializeDialogue: true);

        return $locked['result'] ?? ['status' => DirectorMoments::SKIPPED, 'reason' => 'inactive'];
    };
    $decisions = ConfigManager::usableDecisionConnectorId($config->get(ConfigManager::LLM_DECISIONS));
    $judge = $decisions === null || $config->get(ConfigManager::DECISIONS_ENABLED) !== true ? null
        : static function (array $context, array $options) use ($decisions, $momentId): string {
            try {
                $result = TypedChoice::forJevConnector($decisions)->choose(new ChoiceQuestion(
                    purpose: 'director.moment',
                    instruction: 'The player is nearby but not talking. Decide whether two of these characters would naturally '
                        . 'start a short conversation with each other right now, and which two. Choose none when nothing would '
                        . 'prompt them, they are strangers with nothing to say, or the moment calls for quiet; most moments need none.',
                    context: $context,
                    options: $options,
                    fallback: ChoiceQuestion::NONE,
                    allowNone: true,
                    timeoutMs: 2500,
                    meta: ['chain_id' => $momentId],
                    noneDescription: 'No pair has a clear reason to talk right now.',
                ));
            } catch (Throwable $exception) {
                Logger::log(Logger::WARN, 'DirectorMomentApi', 'Director moment decision failed (' . $exception::class . ').');

                return ChoiceQuestion::NONE;
            }

            return $result->source === ChoiceResult::SOURCE_MODEL ? (string) $result->chosen : ChoiceQuestion::NONE;
        };

    // Overrides and dialogue.unprompted.decide may narrow the cast, skip or claim the moment (API 1.6).
    $decision = UnpromptedSpeech::decide('director', $playthrough, $gamets, array_column($roster, 'character_id'), null);
    $roster = array_values(array_filter($roster, static fn (array $actor): bool => in_array($actor['character_id'], $decision['candidates'], true)));
    $answer = $decision['outcome'] !== UnpromptedSpeech::SPEAK && !($decision['reason'] === 'override' && $roster === [])
        ? ['status' => DirectorMoments::SKIPPED, 'reason' => (string) $decision['reason']]
        : (new DirectorMoments($setting, $quiet, $withLock, $judge))->decide($playthrough, $session, $momentId, $gamets, $roster);
    if (($answer['status'] ?? null) === DirectorMoments::SKIPPED) {
        Logger::log(Logger::DEBUG, 'DirectorMomentApi', 'Moment skipped: ' . ($answer['reason'] ?? 'unknown'));
    }
    sendJsonResponse(200, ['type' => DIRECTOR_MOMENT_TYPE] + $answer);
} catch (JsonException|InvalidArgumentException $exception) {
    sendErrorResponse(400, $exception->getMessage());
} catch (Throwable $exception) {
    Logger::log(Logger::ERROR, 'DirectorMomentApi', $exception->getMessage());
    sendErrorResponse(503, 'The automatic director is unavailable.');
}

/**
 * Returns the checked roster: 0 to 6 nearby NPCs with rid, character_id, distance and follower.
 *
 * @return list<array{rid: string, character_id: int, distance: float, follower: bool}>
 */
function directorMomentRoster(mixed $roster): array
{
    if (!is_array($roster) || !array_is_list($roster) || count($roster) > DirectorMoments::MAX_ROSTER) {
        throw new InvalidArgumentException('A director moment lists zero to six nearby NPCs.');
    }
    $actors = [];
    $seenRids = [];
    $seenCharacters = [];
    foreach ($roster as $actor) {
        if (!is_array($actor) || array_diff(array_keys($actor), ['rid', 'character_id', 'distance', 'follower']) !== []) {
            throw new InvalidArgumentException('A director moment actor carries only rid, character_id, distance and follower.');
        }
        $rid = RuntimeId::tryParse($actor['rid'] ?? null);
        $characterId = $actor['character_id'] ?? null;
        $distance = $actor['distance'] ?? null;
        $follower = $actor['follower'] ?? false;
        if ($rid === null || $rid->isPlayer() || $rid->value === '00000000'
            || !is_int($characterId) || $characterId < 1 || $characterId > 2147483647
            || (!is_int($distance) && !is_float($distance)) || $distance < 0 || $distance > 100000
            || !is_bool($follower) || isset($seenRids[$rid->value]) || isset($seenCharacters[$characterId])) {
            throw new InvalidArgumentException('Each director moment actor needs its runtime id, character id, distance and follower flag once.');
        }
        $seenRids[$rid->value] = true;
        $seenCharacters[$characterId] = true;
        $actors[] = ['rid' => $rid->value, 'character_id' => $characterId, 'distance' => (float) $distance, 'follower' => $follower];
    }

    return $actors;
}
