<?php

/**
 * Bridges a local browser and the game plugin to notify-server's internal /narration/ routes.
 *
 * api/index.php dispatches here early, only for the exact canonical path, before PluginHost::shared()
 * is built and before any API_REQUEST filter runs, so no plugin sees its body, cookie or answer.
 * Unlike narrator/checkpoint, which is reached only after those filters, it never passes through them.
 *
 * Every request must come straight from this machine: a loopback peer, a loopback Host and no
 * forwarding header (LocalNarrationBroker::isStrictlyLoopback). A web server login changes
 * nothing: REMOTE_USER is never read, so the remote login LocalAccess accepts is refused here. A
 * loopback peer proves only the last hop, never where a page came from: a reverse proxy on this
 * machine that strips forwarding headers makes every remote client look local and is not
 * supported in front of this route.
 *
 * Both callers post application/json and are told apart by their exact body:
 * - The game plugin (CHIM NarratorWeb::PAIR_PATH) posts exactly {"action":"pair","proof","code"},
 *   with no Origin, Referer or Sec-Fetch-* header, so no page can send it. Only proof and code go
 *   to /narration/pair, and the answer is {"ok":true} or {"ok":false,"error":...}. When the player
 *   approves a staged edit, it posts exactly {"action":"approve","operation","proof"} the same way,
 *   with a fresh proof of the socket the edit was staged over; only operation and proof go to
 *   /narration/approve. A browser can never approve: it has no proof, and approve is not one of
 *   its actions.
 * - The browser posts {"action",...} with an Origin of exactly this request's scheme and Host,
 *   and Sec-Fetch-Site same-origin when it sends one. "open" starts a session whose secret lives
 *   only in a host-only, HttpOnly, SameSite=Strict cookie for this path with no expiry, never in a
 *   body, URL or log; every other action needs that cookie, and nothing opens or pairs a session
 *   implicitly:
 *     open {} -> {"ok":true}   code {} -> {"code"}   probe {}   snapshot {}   close {}
 *     stage {"guard","narrator_id","settings"}   status {"operation"}
 *   The other answers are the relay's, rebuilt by the broker from the game's allowed fields. A
 *   staged edit holds all six settings and waits for the player's approval in game. A state of applied always comes with its
 *   receipt in that same status answer; receipt_unavailable means the game said applied but its
 *   one receipt never reached this browser, so it is not known to have applied and the page keeps
 *   its draft. Nothing here falls back to /rpc.
 * Answers are never cached, no CORS header is ever sent, and nothing is logged.
 */
declare(strict_types=1);

use Chevo\Lib\RequestBody;
use Chevo\Managers\Narrator\LocalNarrationBroker;

$answer = static function (int $status, array $body): void {
    http_response_code($status);
    header('Content-Type: application/json; charset=utf-8');
    echo json_encode($body, JSON_THROW_ON_ERROR);
};
header('Cache-Control: no-store');
header('X-Content-Type-Options: nosniff');

// Each browser action with its exact fields besides "action", in sorted order.
$actions = [
    'open' => [],
    'code' => [],
    'probe' => [],
    'snapshot' => [],
    'stage' => ['guard', 'narrator_id', 'settings'],
    'status' => ['operation'],
    'close' => [],
];
$cookie = 'chevo_narration';
$headers = [];
foreach ($_SERVER as $name => $value) {
    if (is_string($name) && str_starts_with($name, 'HTTP_') && is_string($value)) {
        $headers[strtolower(str_replace('_', '-', substr($name, 5)))] = $value;
    }
}
$browserHeaders = array_filter($headers, static fn (string $name): bool => !in_array($name, ['origin', 'referer'], true) && !str_starts_with($name, 'sec-fetch-'), ARRAY_FILTER_USE_KEY);
$contentType = strtolower(trim(explode(';', (string) ($_SERVER['CONTENT_TYPE'] ?? ''))[0]));
$length = (string) ($_SERVER['CONTENT_LENGTH'] ?? '');

if (($_SERVER['REQUEST_METHOD'] ?? '') !== 'POST') {
    header('Allow: POST');
    $answer(405, ['error' => 'method_not_allowed']);
    return;
}
if (!LocalNarrationBroker::isStrictlyLoopback('[' . (is_string($_SERVER['REMOTE_ADDR'] ?? null) ? $_SERVER['REMOTE_ADDR'] : '') . ']:0', $browserHeaders)) {
    $answer(403, ['error' => 'local_only']);
    return;
}
if (($_SERVER['QUERY_STRING'] ?? '') !== '' || $contentType !== 'application/json') {
    $answer(400, ['error' => 'bad_request']);
    return;
}
if (!ctype_digit($length) || (int) $length > LocalNarrationBroker::MAX_STAGE_BODY_BYTES) {
    $answer(ctype_digit($length) ? 413 : 411, ['error' => ctype_digit($length) ? 'too_large' : 'length_required']);
    return;
}
RequestBody::limit(LocalNarrationBroker::MAX_STAGE_BODY_BYTES);
$body = RequestBody::read();
try {
    $request = is_string($body) && strlen($body) <= LocalNarrationBroker::MAX_STAGE_BODY_BYTES ? json_decode($body, true, 8, JSON_THROW_ON_ERROR) : null;
} catch (JsonException) {
    $request = null;
}
$fields = is_array($request) && ($request === [] || !array_is_list($request)) ? array_map('strval', array_keys($request)) : null;
if ($fields === null) {
    $answer(400, ['error' => 'bad_request']);
    return;
}
sort($fields);

// The relay is reached only at a configured literal loopback address, never through a name, a proxy or a redirect.
$config = is_file(__DIR__ . '/../../../config/config.inc.php') ? require __DIR__ . '/../../../config/config.inc.php' : [];
$relayUrl = LocalNarrationBroker::relayBase(is_array($config) ? ($config['internal_api'] ?? null) : null);
$relay = static function (string $route, array $fields) use ($relayUrl): array {
    if ($relayUrl === null) {
        return [503, ['error' => 'relay_not_local']];
    }
    // UTF-8 and slashes go on as sent, so an in-limit edit is not grown into \u escapes; the relay's own
    // bound is checked on these exact bytes, secret included, and nothing larger is sent.
    $payload = json_encode((object) $fields, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
    if (strlen($payload) > LocalNarrationBroker::maxBodyBytes($route)) {
        return [413, ['error' => 'too_large']];
    }
    $handle = curl_init("{$relayUrl}/narration/{$route}");
    curl_setopt_array($handle, [
        CURLOPT_POST => true,
        CURLOPT_POSTFIELDS => $payload,
        // No "Expect: 100-continue": the relay answers a request only once it has the whole body.
        CURLOPT_HTTPHEADER => ['Content-Type: application/json', 'Expect:'],
        CURLOPT_RETURNTRANSFER => true,
        CURLOPT_FOLLOWLOCATION => false,
        CURLOPT_PROTOCOLS => CURLPROTO_HTTP,
        CURLOPT_PROXY => '',
        CURLOPT_NOPROXY => '*',
        CURLOPT_CONNECTTIMEOUT_MS => 1000,
        CURLOPT_TIMEOUT_MS => LocalNarrationBroker::PROBE_TIMEOUT_MS + 2000,
        CURLOPT_MAXFILESIZE => 2097152,
    ]);
    $response = curl_exec($handle);
    $status = (int) curl_getinfo($handle, CURLINFO_RESPONSE_CODE);
    $decoded = is_string($response) ? json_decode($response, true) : null;

    // A redirect is never followed or passed on.
    return $status >= 200 && ($status < 300 || $status >= 400) && is_array($decoded) ? [$status, $decoded] : [503, ['error' => 'relay_unavailable']];
};

// The game plugin: exactly its pair or approve shape, and nothing a browser adds; no cookie is read or set.
$native = $request['action'] ?? null;
if ($native === 'pair' || $native === 'approve') {
    if (count($browserHeaders) !== count($headers)) {
        $answer(403, ['ok' => false, 'error' => 'local_only']);
        return;
    }
    $nativeFields = $native === 'pair' ? LocalNarrationBroker::pairFields($request) : LocalNarrationBroker::approveFields($request);
    if ($nativeFields === null) {
        $answer(400, ['ok' => false, 'error' => 'bad_request']);
        return;
    }
    [$status, $result] = $relay($native, $nativeFields);
    // Success is only the relay's exact approval, never any 200: a malformed one is a relay failure.
    if ($status === 200) {
        $result === ['ok' => true] ? $answer(200, ['ok' => true]) : $answer(502, ['ok' => false, 'error' => 'relay_invalid_response']);
        return;
    }
    $answer($status, ['ok' => false, 'error' => (string) ($result['error'] ?? 'relay_unavailable')]);
    return;
}

// The browser: the exact origin of this request, and an action with exactly its fields.
$https = !empty($_SERVER['HTTPS']) && strtolower((string) $_SERVER['HTTPS']) !== 'off';
$action = is_string($request['action'] ?? null) ? $request['action'] : '';
$names = isset($actions[$action]) ? ['action', ...$actions[$action]] : null;
if ($names !== null) {
    sort($names);
}
if (($headers['origin'] ?? null) !== ($https ? 'https://' : 'http://') . ($headers['host'] ?? '')
    || !in_array($headers['sec-fetch-site'] ?? 'same-origin', ['same-origin'], true)) {
    $answer(403, ['error' => 'same_origin_only']);
    return;
}
if ($names === null || $fields !== $names) {
    $answer(400, ['error' => 'bad_request']);
    return;
}

$path = (string) parse_url((string) ($_SERVER['REQUEST_URI'] ?? ''), PHP_URL_PATH);
$cookieOptions = ['path' => str_ends_with($path, '/api/v1/narrator/web') ? $path : '/api/v1/narrator/web', 'secure' => $https, 'httponly' => true, 'samesite' => 'Strict'];
$secret = is_string($_COOKIE[$cookie] ?? null) && preg_match('/^[A-Za-z0-9_-]{43}$/D', $_COOKIE[$cookie]) === 1 ? $_COOKIE[$cookie] : null;
if ($action === 'open') {
    if ($secret !== null) {
        $relay('close', ['secret' => $secret]);
    }
    [$status, $result] = $relay('session', []);
    $opened = $status === 200 && is_string($result['secret'] ?? null) && preg_match('/^[A-Za-z0-9_-]{43}$/D', $result['secret']) === 1;
    setcookie($cookie, $opened ? $result['secret'] : '', $cookieOptions + ($opened ? [] : ['expires' => 1]));
    $answer($opened ? 200 : $status, $opened ? ['ok' => true] : ['error' => (string) ($result['error'] ?? 'relay_unavailable')]);
    return;
}
if ($secret === null) {
    $answer(401, ['error' => 'no_session']);
    return;
}

unset($request['action']);
[$status, $result] = $relay($action, ['secret' => $secret] + $request);
if ($action === 'close' || ($result['error'] ?? null) === 'unknown_session') {
    setcookie($cookie, '', $cookieOptions + ['expires' => 1]);
}
unset($result['secret']);
// Applied is only ever told with its receipt in this same answer; anything else reads receipt_unavailable.
if (($result['state'] ?? null) === 'applied' && ($action !== 'status' || !is_string($result['receipt'] ?? null) || $result['receipt'] === '')) {
    $result = ['ok' => true, 'operation' => $result['operation'] ?? null, 'state' => 'receipt_unavailable'];
}
$answer($status, $result);
