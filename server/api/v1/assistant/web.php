<?php

/**
 * Serves the distro assistant web widget: /api/v1/assistant/{status,settings,conversations,turns,proposals,audit}.
 *
 * Answered before the plugin host is built, so no plugin sees questions, answers or proposals.
 * Every method needs LocalAccess (a web-server-authenticated user, or a direct loopback browser);
 * every POST also needs SameOriginRequest with X-Chevo-Request: assistant and a JSON body of at most
 * MAX_BODY bytes, all checked before the database opens. A turn or an approved change answers 202 at
 * once and finishes after the response; the widget polls. Errors are fixed codes; bodies are never logged.
 *
 *   GET  status                               enabled, name, model, distro reach, pending change
 *   POST settings {fields}                    save assistant settings (enabled, in_game, name, connector_id, tts_connector_id, voice)
 *   GET  conversations | POST conversations   list | create a web conversation
 *   GET  conversations/{id}?after=N           messages after N, open turn, proposal cards
 *   POST conversations/{id}/messages {text, page?}   start a turn (202 {turn_id})
 *   POST conversations/{id}/archive
 *   POST turns/{id}/cancel
 *   GET  proposals/{id}
 *   POST proposals/{id}/decide {plan_hash, decision: approve|cancel, confirm_text?}
 *   POST proposals/{id}/undo                  prepares the undo as a new card
 *   GET  audit                                last changes (no prompts or answers)
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Database;
use Chevo\Core\Entities\System\AssistantStore;
use Chevo\Core\Entities\System\LlmConnector;
use Chevo\Core\Entities\System\TtsConnector;
use Chevo\Lib\LocalAccess;
use Chevo\Lib\Logger;
use Chevo\Lib\RequestBody;
use Chevo\Lib\SameOriginRequest;
use Chevo\Managers\AssistantManager\AssistantProposals;
use Chevo\Managers\AssistantManager\AssistantRunner;
use Chevo\Managers\AssistantManager\AssistantSettings;
use Chevo\Managers\AssistantManager\CoreOperations;
use Chevo\Managers\AssistantManager\DistroCli;

const ASSISTANT_WEB_MAX_BODY = 16384;
const ASSISTANT_UUID = '/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/';

/**
 * Answers one web assistant request. Every outcome is sent here; this does not throw.
 */
function handleAssistantWeb(string $method, string $route): void
{
    header('Cache-Control: no-store');
    if (!LocalAccess::allows($_SERVER)) {
        sendJsonResponse(403, ['error' => 'local_only']);
        return;
    }
    $parts = explode('/', $route);
    array_shift($parts);
    $body = [];
    if ($method === 'POST') {
        if (!SameOriginRequest::check($_SERVER, 'assistant')) {
            sendJsonResponse(403, ['error' => 'invalid_origin']);
            return;
        }
        $declared = (string) ($_SERVER['CONTENT_LENGTH'] ?? '');
        if (!ctype_digit($declared)) {
            sendJsonResponse(411, ['error' => 'length_required']);
            return;
        }
        if ((int) $declared > ASSISTANT_WEB_MAX_BODY) {
            sendJsonResponse(413, ['error' => 'too_large']);
            return;
        }
        RequestBody::limit(ASSISTANT_WEB_MAX_BODY);
        $raw = RequestBody::read();
        $decoded = is_string($raw) && $raw !== '' ? json_decode($raw, true, 8) : [];
        if (!is_array($decoded) || ($decoded !== [] && array_is_list($decoded))) {
            sendJsonResponse(400, ['error' => 'invalid']);
            return;
        }
        $body = $decoded;
    } elseif ($method !== 'GET') {
        header('Allow: GET, POST');
        sendJsonResponse(405, ['error' => 'method_not_allowed']);
        return;
    }
    $actor = isset($_SERVER['REMOTE_USER']) && is_string($_SERVER['REMOTE_USER']) && $_SERVER['REMOTE_USER'] !== ''
        ? 'user:' . mb_substr($_SERVER['REMOTE_USER'], 0, 60, 'UTF-8') : 'local';

    try {
        Database::boot();
        $resource = $parts[0] ?? '';
        $id = $parts[1] ?? null;
        $action = $parts[2] ?? null;
        if (count($parts) > 3 || ($id !== null && $resource !== 'settings' && preg_match(ASSISTANT_UUID, $id) !== 1)) {
            sendJsonResponse(404, ['error' => 'not_found']);
            return;
        }
        match (true) {
            $resource === 'status' && $method === 'GET' && $id === null => assistantStatus(),
            $resource === 'settings' && $method === 'POST' && $id === null => assistantSaveSettings($body),
            $resource === 'conversations' && $id === null && $method === 'GET' => sendJsonResponse(200, ['conversations' => AssistantStore::conversations('web')]),
            $resource === 'conversations' && $id === null && $method === 'POST' => sendJsonResponse(201, ['conversation' => AssistantStore::startConversation('web', null)]),
            $resource === 'conversations' && $action === null && $method === 'GET' => assistantConversation($id),
            $resource === 'conversations' && $action === 'messages' && $method === 'POST' => assistantSend($id, $body),
            $resource === 'conversations' && $action === 'archive' && $method === 'POST' => sendJsonResponse(200, ['archived' => AssistantStore::archive($id)]),
            $resource === 'turns' && $action === 'cancel' && $method === 'POST' => sendJsonResponse(200, ['cancelled' => AssistantRunner::cancel($id)]),
            $resource === 'proposals' && $action === null && $method === 'GET' => assistantProposal($id),
            $resource === 'proposals' && $action === 'decide' && $method === 'POST' => assistantDecide($id, $body, $actor),
            $resource === 'proposals' && $action === 'undo' && $method === 'POST' => sendJsonResponse(201, ['proposal' => AssistantProposals::prepareUndo($id)]),
            $resource === 'audit' && $method === 'GET' && $id === null => sendJsonResponse(200, ['audit' => AssistantStore::auditRows(50)]),
            default => sendJsonResponse(404, ['error' => 'not_found']),
        };
    } catch (DomainException $exception) {
        sendJsonResponse($exception->getMessage() === 'rate_limited' ? 429 : 409, ['error' => $exception->getMessage()]);
    } catch (InvalidArgumentException $exception) {
        $code = preg_match('/^[a-z_]{3,40}$/', $exception->getMessage()) === 1 ? $exception->getMessage() : 'invalid';
        sendJsonResponse(in_array($code, ['not_found'], true) ? 404 : 400, ['error' => $code, 'message' => $code === 'invalid' ? $exception->getMessage() : null]);
    } catch (Throwable $exception) {
        Logger::log(Logger::ERROR, 'AssistantApi', 'web_request_failed (' . $exception::class . ')');
        sendJsonResponse(503, ['error' => 'unavailable']);
    }
}

/**
 * Answers the widget status: switches, model, distro reach and whether a change waits.
 */
function assistantStatus(): void
{
    AssistantStore::sweepStaleRunning();
    $settings = AssistantSettings::all();
    $pending = AssistantStore::latestPending();
    $connector = AssistantSettings::connector();
    $operations = CoreOperations::available();
    sendJsonResponse(200, [
        'enabled' => $settings['enabled'],
        'name' => $settings['name'],
        'settings' => $settings,
        'connector' => $connector,
        'distro' => [
            'cli' => DistroCli::available(),
            'operations' => $operations,
            'reason' => $operations ? null : CoreOperations::unavailableReason(),
        ],
        'pending' => $pending !== null,
        // The newest waiting card, wherever it was prepared (web or game), so the widget can always show it.
        'pending_proposal' => $pending === null ? null : ['id' => $pending['id'], 'surface' => $pending['surface']],
        'choices' => [
            'llm' => array_map(static fn (LlmConnector $c): array => ['id' => $c->getId(), 'label' => (string) ($c->getLabel() ?? ('#' . $c->getId()))], LlmConnector::listAll()),
            'tts' => array_map(static fn (TtsConnector $c): array => ['id' => $c->getId(), 'label' => (string) ($c->getLabel() ?? ('#' . $c->getId()))], TtsConnector::listAll()),
        ],
        'state' => match (true) {
            !$settings['enabled'] => 'disabled',
            $connector === null => 'no_model',
            !DistroCli::available() => 'limited',
            !$operations => 'read_only',
            default => 'ready',
        },
    ]);
}

/**
 * Saves assistant settings from the panel.
 *
 * @param array<mixed> $body
 */
function assistantSaveSettings(array $body): void
{
    $allowed = ['enabled', 'in_game', 'name', 'connector_id', 'tts_connector_id', 'voice'];
    if ($body === [] || array_diff(array_keys($body), $allowed) !== []) {
        throw new InvalidArgumentException('invalid');
    }
    sendJsonResponse(200, ['settings' => AssistantSettings::save($body)]);
}

/**
 * Answers a conversation's messages after ?after=N, its open turn and the proposal cards it shows.
 */
function assistantConversation(string $id): void
{
    $conversation = AssistantStore::conversation($id);
    if ($conversation === null || $conversation['surface'] !== 'web' && $conversation['surface'] !== 'game') {
        sendJsonResponse(404, ['error' => 'not_found']);
        return;
    }
    AssistantStore::sweepStaleRunning();
    $after = isset($_GET['after']) && is_string($_GET['after']) && ctype_digit($_GET['after']) ? (int) $_GET['after'] : 0;
    $messages = AssistantStore::messages($id, $after);
    $proposals = [];
    foreach ($messages as $message) {
        $proposalId = is_array($message['data'] ?? null) ? ($message['data']['proposal_id'] ?? null) : null;
        if (is_string($proposalId) && !isset($proposals[$proposalId]) && ($proposal = AssistantStore::proposal($proposalId)) !== null) {
            $proposals[$proposalId] = AssistantProposals::publicCard($proposal);
        }
    }
    foreach (AssistantStore::pendingProposals($id) as $pending) {
        $proposals[$pending['id']] = AssistantProposals::publicCard($pending);
    }
    sendJsonResponse(200, [
        'conversation' => $conversation,
        'messages' => array_map(static fn (array $m): array => [
            'id' => (int) $m['id'], 'role' => $m['role'], 'text' => $m['text'], 'turn_id' => $m['turn_id'],
            'proposal_id' => is_array($m['data'] ?? null) ? ($m['data']['proposal_id'] ?? null) : null,
            'source' => is_array($m['data'] ?? null) ? ($m['data']['source'] ?? null) : null,
            'failed' => is_array($m['data'] ?? null) && ($m['data']['failed'] ?? false) === true,
            'created_at' => $m['created_at'],
        ], $messages),
        'open_turn' => assistantOpenTurn($id),
        'proposals' => array_values($proposals),
    ]);
}

/**
 * Returns the conversation's queued or running turn, if any.
 *
 * @return array<string, mixed>|null
 */
function assistantOpenTurn(string $conversationId): ?array
{
    $turn = AssistantStore::openTurn($conversationId);

    return $turn === null ? null : ['id' => $turn['id'], 'state' => $turn['state']];
}

/**
 * Starts a turn and answers 202 before the model runs.
 *
 * @param array<mixed> $body
 */
function assistantSend(string $conversationId, array $body): void
{
    $conversation = AssistantStore::conversation($conversationId);
    if ($conversation === null || $conversation['surface'] !== 'web' || $conversation['archived'] === true) {
        sendJsonResponse(404, ['error' => 'not_found']);
        return;
    }
    if (array_diff(array_keys($body), ['text', 'page']) !== []) {
        throw new InvalidArgumentException('invalid');
    }
    $page = $body['page'] ?? null;
    $page = is_string($page) && preg_match('/^[a-z0-9_-]{1,40}$/', $page) === 1 ? $page : null;
    if (!is_string($body['text'] ?? null)) {
        throw new InvalidArgumentException('invalid');
    }
    $turnId = AssistantRunner::accept($conversationId, 'web', $body['text'], 'web');
    assistantRespondEarly(202, ['turn_id' => $turnId]);
    // execute() never throws; the answer is already sent either way.
    AssistantRunner::execute($turnId, ['surface' => 'web', 'page' => $page]);
}

/**
 * Answers one proposal card.
 */
function assistantProposal(string $id): void
{
    $proposal = AssistantStore::proposal($id);
    if ($proposal === null) {
        sendJsonResponse(404, ['error' => 'not_found']);
        return;
    }
    sendJsonResponse(200, ['proposal' => AssistantProposals::publicCard($proposal)]);
}

/**
 * Decides a proposal: cancel answers at once; approve answers 202 and runs after the response.
 *
 * @param array<mixed> $body
 */
function assistantDecide(string $id, array $body, string $actor): void
{
    if (array_diff(array_keys($body), ['plan_hash', 'decision', 'confirm_text']) !== []
        || !is_string($body['plan_hash'] ?? null) || preg_match('/^[0-9a-f]{64}$/', $body['plan_hash']) !== 1
        || !in_array($body['decision'] ?? null, ['approve', 'cancel'], true)) {
        throw new InvalidArgumentException('invalid');
    }
    $confirm = is_string($body['confirm_text'] ?? null) ? mb_substr($body['confirm_text'], 0, 80, 'UTF-8') : null;
    if ($body['decision'] === 'cancel') {
        sendJsonResponse(200, ['proposal' => AssistantProposals::decide($id, $body['plan_hash'], 'cancel', null, $actor)]);
        return;
    }
    $proposal = AssistantStore::proposal($id);
    if ($proposal === null || !hash_equals((string) $proposal['plan_hash'], $body['plan_hash'])) {
        throw new InvalidArgumentException('not_found');
    }
    $expected = $proposal['card']['confirm_text'] ?? null;
    if (is_string($expected) && $expected !== '' && $confirm !== $expected) {
        throw new InvalidArgumentException('confirmation_mismatch');
    }
    if ($proposal['state'] !== 'pending' || $proposal['expired'] === true) {
        // decide() records the expiry and words the refusal.
        AssistantProposals::decide($id, $body['plan_hash'], 'approve', $confirm, $actor);
        return;
    }
    @set_time_limit(720);
    assistantRespondEarly(202, ['proposal' => AssistantProposals::publicCard(['state' => 'running'] + $proposal)]);
    // The answer is sent; a refusal now (another request decided first) is only logged.
    try {
        AssistantProposals::decide($id, $body['plan_hash'], 'approve', $confirm, $actor);
    } catch (Throwable $exception) {
        Logger::log(Logger::WARN, 'AssistantApi', 'decide_after_response (' . $exception::class . ')');
    }
}

/**
 * Sends the JSON answer and closes the connection, so slow work continues after it.
 *
 * @param array<string, mixed> $payload
 */
function assistantRespondEarly(int $status, array $payload): void
{
    $json = json_encode($payload, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE);
    if (ob_get_level() > 0) {
        ob_end_clean();
    }
    header('Connection: close');
    header('Content-Length: ' . strlen($json));
    header('Content-Type: application/json; charset=utf-8');
    http_response_code($status);
    ignore_user_abort(true);
    echo $json;
    if (function_exists('fastcgi_finish_request')) {
        fastcgi_finish_request();
    } else {
        flush();
    }
}

handleAssistantWeb($method, $route);
