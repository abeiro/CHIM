<?php

/**
 * Checks and answers /api/v1/edit/action-policy, apart from HTTP.
 *
 * - GET /                 {"actions": [projection, ...]} for every built-in action, in catalog order
 * - PUT /core/{action_id} {"expected_revision", "policy"} → {"action", "changed"}
 *
 * A write replaces the whole policy: an empty object clears it. expected_revision is the row
 * revision the page read, which ActionMetadataEditor also checks, so neither editor overwrites
 * the other's newer save. Writes are local and same-origin only, with X-Chevo-Request: action-policy.
 */
declare(strict_types=1);

namespace Chevo\Managers\ActionsManager;

use Chevo\Core\DbManager\Dao\ActionMetadataDAO;
use Chevo\Lib\LocalAccess;
use Chevo\Lib\SameOriginRequest;
use InvalidArgumentException;
use JsonException;

final class ActionPolicyEditor
{
    public const MARKER = 'action-policy';
    public const MAX_BODY_BYTES = 16384;

    /**
     * Returns why a request is refused before any database work, or null when it may go on.
     *
     * @param array<string, mixed> $server
     */
    public static function refusal(array $server, string $method): ?string
    {
        if (!LocalAccess::allows($server)) {
            return 'forbidden';
        }

        return $method !== 'GET' && !SameOriginRequest::check($server, self::MARKER) ? 'invalid_origin' : null;
    }

    /**
     * Reads the path: [] lists, [core, id] names one editable built-in. Anything else is null.
     *
     * @param list<string> $segments
     * @return array{kind: string, id?: string}|null
     */
    public static function path(array $segments): ?array
    {
        if ($segments === [] || $segments === ['']) {
            return ['kind' => 'list'];
        }
        if (count($segments) !== 2 || $segments[0] !== ActionMetadata::OWNER
            || !ActionMetadata::acceptsActionId($segments[1]) || ActionEligibility::fields($segments[1]) === null) {
            return null;
        }

        return ['kind' => 'action', 'id' => $segments[1]];
    }

    /**
     * Returns the methods a path accepts.
     *
     * @param array{kind: string} $path
     * @return list<string>
     */
    public static function methods(array $path): array
    {
        return $path['kind'] === 'list' ? ['GET'] : ['PUT'];
    }

    /**
     * Checks a write body and returns the expected revision and the normalized policy.
     *
     * @return array{expected_revision: int, policy: array<string, mixed>}
     * @throws InvalidArgumentException When the body is not that shape or a value is not allowed.
     */
    public static function readBody(string|false $body, string $id): array
    {
        if (!is_string($body) || $body === '') {
            throw new InvalidArgumentException('A JSON object body is required.');
        }
        if (strlen($body) > self::MAX_BODY_BYTES) {
            throw new InvalidArgumentException('The body is too large.');
        }
        try {
            $values = json_decode($body, true, 8, JSON_THROW_ON_ERROR);
        } catch (JsonException) {
            throw new InvalidArgumentException('The body is not valid JSON.');
        }
        if (!is_array($values) || array_is_list($values)) {
            throw new InvalidArgumentException('The body must be a JSON object.');
        }
        $keys = array_keys($values);
        sort($keys);
        if ($keys !== ['expected_revision', 'policy']) {
            throw new InvalidArgumentException('The body must contain expected_revision and policy, and nothing else.');
        }
        $revision = $values['expected_revision'];
        if (!is_int($revision) || $revision < 0) {
            throw new InvalidArgumentException('expected_revision must be a whole number of 0 or more.');
        }

        return ['expected_revision' => $revision, 'policy' => ActionEligibility::normalize($id, $values['policy'])];
    }

    /**
     * Runs one checked request and returns its HTTP status and JSON body.
     *
     * @param array{kind: string, id?: string} $path
     * @param array{expected_revision: int, policy: array<string, mixed>}|null $change
     * @return array{status: int, body: array<string, mixed>}
     */
    public static function answer(array $path, ?array $change): array
    {
        if ($change === null) {
            $stored = [];
            foreach (ActionMetadataDAO::readPolicies() as $row) {
                if ($row['owner'] === ActionMetadata::OWNER) {
                    $stored[$row['id']] = $row;
                }
            }
            $actions = [];
            foreach (ActionEligibility::actionIds() as $id) {
                $row = $stored[$id] ?? null;
                $actions[] = ActionEligibility::project($id, $row['revision'] ?? 0, $row === null ? [] : $row['policy']);
            }

            return ['status' => 200, 'body' => ['actions' => $actions]];
        }
        $id = (string) $path['id'];
        $result = ActionMetadataDAO::applyPolicy(ActionMetadata::OWNER, $id, $change['expected_revision'], $change['policy']);
        $action = ActionEligibility::project($id, $result['revision'], $result['policy']);
        if ($result['outcome'] !== ActionMetadataDAO::ACCEPTED) {
            return ['status' => 409, 'body' => ['error' => 'stale_revision', 'revision' => $result['revision'], 'action' => $action]];
        }

        return ['status' => 200, 'body' => ['action' => $action, 'changed' => $result['changed']]];
    }
}
