<?php

/**
 * Lets the player on this machine preview, request, cancel and read diary entries an NPC writes about played dialogue involving that NPC.
 *
 * Every route is POST with a JSON object (RequestedDiaries):
 *   /api/v1/diary/preview  {"playthrough_id", "session_id", "character_id"}
 *       the attributed lines that would be sent, the connector's label and host, and
 *       the source_fingerprint of both; no provider is contacted.
 *   /api/v1/diary/request  {"playthrough_id", "session_id", "character_id",
 *       "source_fingerprint", "operation_id", "consent": true}
 *       one call to the NPC's Diary Connector, or the entry already written
 *       for the same lines.
 *   /api/v1/diary/cancel   {"operation_id"} stops that request; the answer
 *       says "cancelled" or "already_written".
 *   /api/v1/diary/entries  {"playthrough_id", "session_id", "character_id", "limit"?, "include_automatic"?}
 *   /api/v1/diary/book     {"playthrough_id", "session_id", "character_id", "offset"?, "include_automatic"?}
 *       one page (10) of the NPC's diary book: requested, automatic (when asked) and Background Life entries,
 *       newest first, each with provenance, game_date and game_time, and "more" when older entries exist.
 *   /api/v1/diary/diarists {"playthrough_id", "session_id", "include_automatic"?}
 *       the NPCs with entries in this playthrough (at most 200), most recent writer first, with counts.
 *
 * The automatic diaries a party NPC writes after a finished wait (WaitDiaries):
 *   /api/v1/diary/wait-consent         {"playthrough_id", "session_id", "character_id"}
 *       the NPC's connector label and host, the consent_fingerprint of the
 *       author and destination, and whether a standing consent holds now.
 *   /api/v1/diary/wait-consent/grant   {"playthrough_id", "session_id", "character_id",
 *       "consent_fingerprint", "consent": true}
 *   /api/v1/diary/wait-consent/revoke  {"playthrough_id", "character_id"}
 *   /api/v1/diary/wait-entries         {"playthrough_id", "session_id", "character_id", "limit"?, "include_automatic"?}
 *
 * api/index.php requires this script before the plugin host is built, so
 * no plugin filter sees the lines, the entries or the answer. Every route
 * needs a strictly local request (LocalAccess without the web server login a
 * remote user may carry) and a page of this server (SameOriginRequest with
 * X-Chevo-Request: requested-diary), and declares a body of at most 512
 * bytes; this is checked before the database is opened. Closing the page
 * does not stop a running request: the server finishes it and frees the
 * lock, so stopping one is an explicit cancel. Refusals and failures answer
 * {"error", "code"} with fixed text; no line, entry or provider message is
 * ever repeated in them or logged.
 *
 *   200  preview, entry (with "created"), cancel state, or entries
 *   400  invalid_input, consent_required
 *   403  forbidden (not this machine), invalid_origin
 *   404  unknown_route, unknown_character
 *   405  method_not_allowed
 *   409  no_loaded_game, no_diary_connector, connector_unusable, no_sources, stale_source,
 *        busy, operation_reused, cancelled, stale_load
 *   411, 413  length_required, too_large
 *   502  provider_failed (nothing stored; asking again is allowed)
 *   503  unavailable
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Lib\LocalAccess;
use Chevo\Lib\Logger;
use Chevo\Lib\RequestBody;
use Chevo\Lib\SameOriginRequest;
use Chevo\Managers\Diary\RequestedDiaries;
use Chevo\Managers\Diary\WaitDiaries;

require_once __DIR__ . '/../../../vendor/autoload.php';

// A request the page stops waiting for still finishes, so its claim and lock are always released here.
ignore_user_abort(true);
header('Cache-Control: no-store');
header('X-Content-Type-Options: nosniff');

const REQUESTED_DIARY_MAX_BODY_BYTES = 512;
const REQUESTED_DIARY_ACTIONS = ['diary/preview' => 'preview', 'diary/request' => 'submit', 'diary/cancel' => 'cancel', 'diary/entries' => 'entries',
    'diary/book' => 'book', 'diary/diarists' => 'diarists'];
const WAIT_DIARY_ACTIONS = ['diary/wait-consent' => 'consentPreview', 'diary/wait-consent/grant' => 'grantConsent',
    'diary/wait-consent/revoke' => 'revokeConsent', 'diary/wait-entries' => 'entries'];
const REQUESTED_DIARY_ERRORS = [
    'method_not_allowed' => [405, 'Method not allowed. Use POST.'],
    'unknown_route' => [404, 'Unknown diary route.'],
    'forbidden' => [403, 'Diaries only answer a browser on this machine (localhost).'],
    'invalid_origin' => [403, 'Diaries only accept requests from this server\'s own pages.'],
    'length_required' => [411, 'Content-Length is required.'],
    'too_large' => [413, 'The request is too large.'],
    'invalid_input' => [400, 'Send only the JSON fields this diary route accepts.'],
    'consent_required' => [400, 'Confirm that these lines may be sent to the Diary Connector.'],
    'no_loaded_game' => [409, 'This game is no longer the one loaded. Reload the page.'],
    'unknown_character' => [404, 'Unknown character.'],
    'no_diary_connector' => [409, 'The profile assigned to this character has no Diary Connector.'],
    'connector_unusable' => [409, 'The Diary Connector of this character\'s profile cannot write text.'],
    'no_sources' => [409, 'No played dialogue involving this character is available for a diary yet.'],
    'stale_source' => [409, 'The lines or the Diary Connector changed after the preview. Preview again before sending.'],
    'busy' => [409, 'Another diary request of this game is running. Wait for it to finish or cancel it.'],
    'operation_reused' => [409, 'This request ID was already used for other lines. Preview again.'],
    'cancelled' => [409, 'The diary request was cancelled. Nothing was written.'],
    'stale_load' => [409, 'The game was saved or loaded while the entry was written. Nothing was kept; preview again.'],
    'provider_failed' => [502, 'The Diary Connector did not write a usable entry. Nothing was kept; you may try again.'],
    'unavailable' => [503, 'Diaries are unavailable on the server right now.'],
];

/**
 * Answers one fixed refusal or failure by its code, with its status and fixed text only.
 */
function sendRequestedDiaryError(string $code): void
{
    [$status, $error] = REQUESTED_DIARY_ERRORS[$code];
    if ($code === 'method_not_allowed') {
        header('Allow: POST');
    }
    sendJsonResponse($status, ['error' => $error, 'code' => $code]);
}

/**
 * Returns the refusal code of a request before its body is read or the database is opened, or null.
 *
 * @param array<string, mixed> $server The request's $_SERVER values.
 */
function requestedDiaryRefusal(array $server, string $route, string $method): ?string
{
    if (!isset(REQUESTED_DIARY_ACTIONS[$route]) && !isset(WAIT_DIARY_ACTIONS[$route])) {
        return 'unknown_route';
    }
    if ($method !== 'POST') {
        return 'method_not_allowed';
    }
    // A user the web server logged in may still be remote, so only this machine counts, as for the Diaries page.
    if (!LocalAccess::allows(array_diff_key($server, ['REMOTE_USER' => true, 'AUTH_TYPE' => true]))) {
        return 'forbidden';
    }
    if (!SameOriginRequest::check($server, RequestedDiaries::MARKER)) {
        return 'invalid_origin';
    }
    $declaredLength = (string) ($server['CONTENT_LENGTH'] ?? '');

    return match (true) {
        !ctype_digit($declaredLength) => 'length_required',
        (int) $declaredLength > REQUESTED_DIARY_MAX_BODY_BYTES => 'too_large',
        default => null,
    };
}

$method = $method ?? ($_SERVER['REQUEST_METHOD'] ?? 'GET');
$route = $route ?? '';

try {
    $refusal = requestedDiaryRefusal($_SERVER, $route, $method);
    if ($refusal !== null) {
        sendRequestedDiaryError($refusal);
        return;
    }
    RequestBody::limit(REQUESTED_DIARY_MAX_BODY_BYTES);
    $body = RequestBody::read();
    if ($body === false || strlen($body) > REQUESTED_DIARY_MAX_BODY_BYTES) {
        sendRequestedDiaryError($body === false ? 'invalid_input' : 'too_large');
        return;
    }
    try {
        $input = json_decode($body, true, 2, JSON_THROW_ON_ERROR);
    } catch (JsonException) {
        sendRequestedDiaryError('invalid_input');
        return;
    }
    if (!is_array($input) || ($input !== [] && array_is_list($input))) {
        sendRequestedDiaryError('invalid_input');
        return;
    }

    Database::boot();
    $answer = isset(WAIT_DIARY_ACTIONS[$route])
        ? (new WaitDiaries())->{WAIT_DIARY_ACTIONS[$route]}($input)
        : (new RequestedDiaries())->{REQUESTED_DIARY_ACTIONS[$route]}($input);
    sendJsonResponse(200, $answer);
} catch (InvalidArgumentException) {
    sendRequestedDiaryError('invalid_input');
} catch (DomainException $exception) {
    $code = $exception->getMessage();
    if (!isset(REQUESTED_DIARY_ERRORS[$code])) {
        Logger::log(Logger::ERROR, 'RequestedDiaryApi', 'refused ' . $exception::class);
        $code = 'unavailable';
    }
    sendRequestedDiaryError($code);
} catch (Throwable $exception) {
    Logger::log(Logger::ERROR, 'RequestedDiaryApi', 'failed ' . $exception::class);
    sendRequestedDiaryError('unavailable');
}
